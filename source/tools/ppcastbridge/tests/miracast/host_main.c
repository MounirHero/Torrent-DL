// host test driver: the Miracast receiver alone, turned on (tests/miracast/run_test.sh)
#include <signal.h>
extern int miracast_run(volatile int *run);
extern volatile int g_mc_enabled;
static volatile int g_run = 1;
static void stop(int s) { (void)s; g_run = 0; }
int main(void) { signal(SIGTERM, stop); signal(SIGINT, stop); signal(SIGPIPE, SIG_IGN); g_mc_enabled = 1; return miracast_run(&g_run); }
