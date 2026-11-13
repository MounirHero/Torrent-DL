/* PS Play v9.84: the console's local time. Inside the title sandbox there is no time zone file, so libc's localtime()
 * gives UTC and every clock in PS Play was off by the console's offset. localtime / localtime_r are wrapped at link time
 * (tools/build.sh) to use the time zone and summer time set in the console's settings (System Service parameters
 * 4 = time zone in minutes, 5 = summer time). Also used by the Windows host inside eboot.bin. */
#include <stdio.h>
#include <time.h>

int sceSystemServiceParamGetInt(int param_id, int *value);

static long g_offset = -1000000;
long psplay_utc_offset_seconds(void)
{
    if (g_offset == -1000000)
    {
        int tz = 0, dst = 0;
        if (sceSystemServiceParamGetInt(4, &tz) != 0) tz = 0;
        if (sceSystemServiceParamGetInt(5, &dst) != 0) dst = 0;
        if (tz < -14 * 60 || tz > 14 * 60) tz = 0; /* not minutes: ignore */
        g_offset = (long)tz * 60 + (dst ? 3600 : 0);
        FILE *f = fopen("/data/ps_play/logs/timezone.txt", "w"); /* for the logs: what the console said */
        if (f) { fprintf(f, "time zone %d min, summer time %d -> UTC%+ld s\n", tz, dst, g_offset); fclose(f); }
    }
    return g_offset;
}

/* UTC broken down, without gmtime_r (not among the title's imports) */
static struct tm *civil(long long t, struct tm *out)
{
    long long days = t / 86400, rem = t % 86400;
    if (rem < 0) { rem += 86400; days--; }
    out->tm_hour = (int)(rem / 3600);
    out->tm_min = (int)(rem % 3600 / 60);
    out->tm_sec = (int)(rem % 60);
    out->tm_wday = (int)((days + 4) % 7 + 7) % 7; /* 1970-01-01 was a Thursday */
    long long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = (long long)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    out->tm_year = (int)(y - 1900);
    out->tm_mon = (int)m - 1;
    out->tm_mday = (int)d;
    static const int cum[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    const int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    out->tm_yday = cum[out->tm_mon] + out->tm_mday - 1 + (leap && out->tm_mon > 1);
    out->tm_isdst = 0;
    return out;
}

struct tm *__wrap_localtime_r(const time_t *t, struct tm *out)
{
    if (!t || !out) return 0;
    return civil((long long)*t + psplay_utc_offset_seconds(), out);
}

struct tm *__wrap_localtime(const time_t *t)
{
    static __thread struct tm r;
    return __wrap_localtime_r(t, &r);
}
