// PS Play Native GL v7.25 - stack minimo per ogni thread del processo.
// tools/build.sh collega con --wrap=pthread_create quando questo file esiste.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <pthread.h>
#include <stddef.h>

#define PP_MIN_STACK ((size_t)1024 * 1024)

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*fn)(void *), void *arg);

static size_t g_default_stack;

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*fn)(void *), void *arg)
{
    if (attr != NULL)
    {
        size_t ss = 0;
        if (pthread_attr_getstacksize(attr, &ss) == 0 && ss < PP_MIN_STACK)
            pthread_attr_setstacksize((pthread_attr_t *)attr, PP_MIN_STACK);
        return __real_pthread_create(thread, attr, fn, arg);
    }
    pthread_attr_t a;
    if (pthread_attr_init(&a) != 0)
        return __real_pthread_create(thread, NULL, fn, arg);
    pthread_attr_setstacksize(&a, PP_MIN_STACK);
    const int rc = __real_pthread_create(thread, &a, fn, arg);
    pthread_attr_destroy(&a);
    return rc;
}

/* stack predefinito della piattaforma (per i log), 0 se non leggibile */
size_t pp_thread_default_stack(void)
{
    if (g_default_stack == 0)
    {
        pthread_attr_t a;
        size_t ss = 0;
        if (pthread_attr_init(&a) == 0)
        {
            pthread_attr_getstacksize(&a, &ss);
            pthread_attr_destroy(&a);
        }
        g_default_stack = ss;
    }
    return g_default_stack;
}
