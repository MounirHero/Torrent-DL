#include <stdio.h>
#include <stdarg.h>
#include <ps5/klog.h>
volatile int onion_log_runtime_level = 3;
void onion_log_write(int level, const char *fmt, ...) {
    (void)level; char buf[512]; va_list ap; va_start(ap,fmt); vsnprintf(buf,sizeof buf,fmt,ap); va_end(ap); klog_printf("%s\n",buf);
}
void onion_log_emergency(const char *fmt, ...) {
    char buf[256]; va_list ap; va_start(ap,fmt); vsnprintf(buf,sizeof buf,fmt,ap); va_end(ap); klog_printf("%s\n",buf);
}
void onion_log_configure(const char *a, const char *b) { (void)a;(void)b; }
void onion_log_configure_crash(const char *a) { (void)a; }
void onion_log_set_max_bytes(unsigned long n) { (void)n; }
void onion_log_set_level(int l) { onion_log_runtime_level=l; }
int  onion_log_get_level(void) { return onion_log_runtime_level; }
void onion_log_shutdown(void) {}
