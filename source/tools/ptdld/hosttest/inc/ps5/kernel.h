/* host test stub of the payload SDK's <ps5/kernel.h>: the service's privilege calls do nothing on a PC */
#pragma once
#include <stdint.h>
#include <sys/types.h>
static inline int kernel_set_ucred_authid(pid_t p, uint64_t a) { (void)p; (void)a; return 0; }
static inline int kernel_set_ucred_caps(pid_t p, const uint8_t *c) { (void)p; (void)c; return 0; }
static inline int kernel_set_ucred_uid(pid_t p, uid_t u) { (void)p; (void)u; return 0; }
static inline intptr_t kernel_get_root_vnode(void) { return 0; }
static inline int kernel_set_proc_rootdir(pid_t p, intptr_t v) { (void)p; (void)v; return 0; }
static inline uint64_t kernel_get_ucred_authid(pid_t p) { (void)p; return 0; }
