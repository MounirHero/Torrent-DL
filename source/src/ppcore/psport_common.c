#include "psport_common.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char PSPORT_B64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

char *psport_url_escape(const char *s)
{
    static const char safe[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.~";
    size_t n, i, j;
    char *o;
    if (!s) return NULL;
    n = strlen(s);
    o = (char *)malloc(n * 3 + 1);
    if (!o) return NULL;
    for (i = 0, j = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 128 && strchr(safe, c) != NULL) {
            o[j++] = (char)c;
        } else {
            o[j++] = '%';
            o[j++] = "0123456789ABCDEF"[(c >> 4) & 0xF];
            o[j++] = "0123456789ABCDEF"[c & 0xF];
        }
    }
    o[j] = '\0';
    return o;
}

char *psport_url_build(const char *scheme, const char *host, int port,
                       const char *path, const char *query)
{
    int default_port = scheme && strcmp(scheme, "https") == 0 ? 443 : 80;
    int has_port = port > 0 && port != default_port;
    size_t cap = strlen(scheme) + strlen(host) + 16
        + (path ? strlen(path) : 0) + (query ? strlen(query) + 1 : 0) + 1;
    char *o = (char *)malloc(cap);
    size_t j = 0;
    if (!o) return NULL;
    j += (size_t)snprintf(o + j, cap - j, "%s://%s", scheme, host);
    if (has_port) j += (size_t)snprintf(o + j, cap - j, ":%d", port);
    if (path && path[0]) j += (size_t)snprintf(o + j, cap - j, "%s", path);
    if (query && query[0]) j += (size_t)snprintf(o + j, cap - j, "?%s", query);
    return o;
}

char *psport_strdup(const char *s)
{
    size_t n;
    char *o;
    if (!s) return NULL;
    n = strlen(s) + 1;
    o = (char *)malloc(n);
    if (o) memcpy(o, s, n);
    return o;
}

const char *psport_json_str(void *item)
{
    cJSON *it = (cJSON *)item;
    if (it && cJSON_IsString(it) && it->valuestring) return it->valuestring;
    return "";
}

long long psport_json_num(void *item, long long fallback)
{
    cJSON *it = (cJSON *)item;
    if (it && cJSON_IsNumber(it)) return (long long)it->valuedouble;
    if (it && cJSON_IsString(it) && it->valuestring && it->valuestring[0])
        return atoll(it->valuestring);
    return fallback;
}

int psport_basic_auth_hdr(char *out, size_t cap, const char *user, const char *pass)
{
    char raw[256];
    size_t n, i;
    size_t o = 0;
    if (!out || cap < 32) return -1;
    snprintf(raw, sizeof(raw), "%s:%s", user ? user : "", pass ? pass : "");
    n = strlen(raw);
    o += (size_t)snprintf(out + o, cap - o, "Authorization: Basic ");
    for (i = 0; i < n; i += 3) {
        unsigned a = (unsigned char)raw[i];
        unsigned b = i + 1 < n ? (unsigned char)raw[i + 1] : 0;
        unsigned c = i + 2 < n ? (unsigned char)raw[i + 2] : 0;
        unsigned v = (a << 16) | (b << 8) | c;
        if (o + 5 >= cap) return -1;
        out[o++] = PSPORT_B64[(v >> 18) & 63];
        out[o++] = PSPORT_B64[(v >> 12) & 63];
        out[o++] = (i + 1 < n) ? PSPORT_B64[(v >> 6) & 63] : '=';
        out[o++] = (i + 2 < n) ? PSPORT_B64[v & 63] : '=';
    }
    out[o] = '\0';
    return 0;
}

int psport_is_empty(const char *s)
{
    return !s || !s[0];
}
