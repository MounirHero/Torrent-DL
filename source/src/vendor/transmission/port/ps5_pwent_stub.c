/* v101.122: prospero libc ha getpwuid() ma non endpwent().
 * Transmission 3.00 (platform.c getHomeDir) chiama endpwent()
 * senza guard: stub no-op, su PS5 non esiste un passwd database reale. */
void endpwent(void) { }
