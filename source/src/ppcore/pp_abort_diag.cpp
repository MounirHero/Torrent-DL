// pp_abort_diag.cpp - PS Play v1.005 b39: the reason of an abort, in the log before the SIGABRT crash report.
// Build 38: the AMPR LZ4 backend died with SIGABRT in libc's abort and no stack - two sources leave a message we lost:
//   * libc++ assertions (hardening: an index out of range, a bad iterator...) call std::__libcpp_verbose_abort(fmt, ...);
//     libc++ defines it WEAK, so this strong definition replaces it and writes the message first;
//   * an exception nobody catches ends in std::terminate: the handler writes its type (no try/catch: -fno-exceptions).
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <typeinfo>
#include <cxxabi.h>
extern "C" void pp_log_write(const char *cat, const char *func, const char *fmt, ...);
namespace std { inline namespace __1 {
[[noreturn]] void __libcpp_verbose_abort(const char *format, ...)
{
    char msg[600];
    va_list ap;
    va_start(ap, format);
    vsnprintf(msg, sizeof msg, format, ap);
    va_end(ap);
    pp_log_write("abort", "libc++", "%s", msg);
    std::abort();
}
} }
static void pp_terminate()
{
    const std::type_info *t = abi::__cxa_current_exception_type();
    int st = 0;
    char *name = t ? abi::__cxa_demangle(t->name(), nullptr, nullptr, &st) : nullptr;
    pp_log_write("abort", "terminate", "std::terminate: uncaught exception of type %s", name ? name : (t ? t->name() : "(none: terminate called directly)"));
    std::abort();
}
extern "C" void pp_abort_diag_install(void) { std::set_terminate(pp_terminate); }
