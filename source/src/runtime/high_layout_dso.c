/* PS Play v9.82: eboot.bin is linked high (code at 0x100000000, tooling/native/ps5-pie-high.ld). The linker's own
 * __dso_handle sits at the image base (address 0), more than 2 GiB from the code that passes it to __cxa_atexit
 * for C++ static objects: a 32-bit PC-relative reference cannot reach it. Defined here, it lives with the data. */
__attribute__((visibility("hidden"))) void *__dso_handle = &__dso_handle;

/* v10.02: libdatachannel/libjuice use thread_local objects with destructors. The PS5 libc has no
 * __cxa_thread_atexit_impl; run the destructor at process exit instead of thread exit (the WebRTC worker
 * threads outlive their thread-locals only at shutdown, so this is safe here). */
extern int __cxa_atexit(void (*func)(void *), void *arg, void *dso);
int __cxa_thread_atexit_impl(void (*func)(void *), void *arg, void *dso)
{
    return __cxa_atexit(func, arg, dso);
}
