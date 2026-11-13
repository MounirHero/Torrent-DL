/* libtinfo.so.5 stand-in for the official LLVM 18 lld build: lld only asks terminfo whether the
 * terminal has colours. Every call reports "no terminal", so lld prints plain messages. */
struct term;
int setupterm(const char *t, int fd, int *err) { (void)t; (void)fd; if (err) *err = -1; return -1; }
int tigetnum(const char *cap) { (void)cap; return -2; }
struct term *set_curterm(struct term *t) { (void)t; return 0; }
int del_curterm(struct term *t) { (void)t; return 0; }
