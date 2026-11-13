/* Stub libtinfo.so.5 for the LLVM 18.1.8 Ubuntu 18.04 binaries (the host has only ncurses 6).
   LLVM uses it only to ask whether the terminal has colours: always "no terminal". */
struct term;
struct term *cur_term = 0;
int setupterm(const char *t, int fd, int *err) { (void)t; (void)fd; if (err) *err = 0; return -1; }
int tigetnum(const char *cap) { (void)cap; return -2; }
struct term *set_curterm(struct term *n) { struct term *o = cur_term; cur_term = n; return o; }
int del_curterm(struct term *t) { (void)t; return 0; }
