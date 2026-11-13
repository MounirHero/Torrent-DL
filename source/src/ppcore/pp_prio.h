/* pp_prio.h - v8.05: priorita' dei thread di sottofondo (PS5: 256 massima, 767 minima) */
#ifndef PP_PRIO_H
#define PP_PRIO_H
#include <pthread.h>
#ifdef __cplusplus
extern "C" {
#endif
int scePthreadSetprio(pthread_t thread, int prio);
static inline void pp_thread_background(void) { scePthreadSetprio(pthread_self(), 760); }
static inline void pp_thread_below_ui(void) { scePthreadSetprio(pthread_self(), 720); }
/* b52: web panel - the accept loop wakes only when someone connects, so it can sit above the default without costing the
 * UI anything; request threads run at the default. At 760 they starved behind a busy 4K UI + browser engine: the panel
 * listened but never accepted ("non si apriva"), and large transfers crawled (logs.tar 61 s, uploads 62 s). */
static inline void pp_thread_server(void) { scePthreadSetprio(pthread_self(), 600); }
static inline void pp_thread_normal(void) { scePthreadSetprio(pthread_self(), 700); }
#ifdef __cplusplus
}
#endif
#endif
