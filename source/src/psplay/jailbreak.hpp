// Escalation privilegi per PS Play: authid/caps completi, uid root e
// fuga dal jail chroot del titolo. Usa le primitive kernel dell'SDK
// ps5-payload (vendored in sdkcrt/): funziona quando l'app e' lanciata da
// un loader che passa i payload_args con kernel RW (HEN/etaHEN/kstuff).
// Senza kernel RW ogni passo fallisce in modo innocuo e l'app resta
// nel sandbox del titolo.
#pragma once

#if defined(__PROSPERO__)
#define PSPLAY_CONSOLE 1
#else
#define PSPLAY_CONSOLE 0
#endif

#if PSPLAY_CONSOLE
extern "C"
{
#include <ps5/kernel.h>
#include "psplay/sdkcrt/payload.h"
#include "psplay/sdkcrt/syscall.h"
int __kernel_init(payload_args_t *args);
extern void *__ps5_process_parameters;
}
#endif

#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace psplay
{

#if !PSPLAY_CONSOLE
inline bool kernel_available() { return false; }
inline bool jailbreak_root() { return false; }
#else
inline bool kernel_available()
{
    static int state = -1; // -1 mai provato, 0 no, 1 si
    if (state >= 0)
        return state == 1;
    state = 0;
    auto *args = static_cast<payload_args_t *>(__ps5_process_parameters);
    // euristica: con i normali ps_strings il primo campo e' argc (piccolo);
    // i payload_args veri hanno puntatori userland e indirizzi kernel alti
    const std::uintptr_t dlsym = reinterpret_cast<std::uintptr_t>(args->sys_dynlib_dlsym);
    if (dlsym < 0x100000 || (dlsym & 3) != 0 || !args->rwpipe || !args->rwpair ||
        args->kpipe_addr == 0 ||
        static_cast<unsigned long>(args->kdata_base_addr) < 0xffff000000000000UL)
        return false;
    if (args->rwpipe[0] < 0 || args->rwpipe[1] < 0 || args->rwpair[0] < 0 ||
        args->rwpair[1] < 0)
        return false;
    // v5.3.3: i fd della pipe kernel devono esistere davvero; se la struttura
    // e' in realta' un ps_strings i valori sarebbero spazzatura e ogni
    // lettura/scrittura kernel successiva crasherebbe il processo
    if (::fcntl(args->rwpipe[0], F_GETFD) < 0 || ::fcntl(args->rwpipe[1], F_GETFD) < 0 ||
        ::fcntl(args->rwpair[0], F_GETFD) < 0 || ::fcntl(args->rwpair[1], F_GETFD) < 0)
        return false;
    if (__crt_syscall_init(args) != 0)
        return false;
    if (__kernel_init(args) != 0)
        return false;
    state = 1;
    return true;
}

inline bool jailbreak_root()
{
    if (!kernel_available())
        return false;
    const pid_t pid = ::getpid();

    // 1) authid di sistema + capability piene
    if (kernel_set_ucred_authid(pid, 0x4801000000000013ULL) != 0)
        return false;
    std::uint8_t caps[16];
    std::memset(caps, 0xff, sizeof(caps));
    kernel_set_ucred_caps(pid, caps);

    // 2) uid/gid root
    const intptr_t ucred = kernel_get_proc_ucred(pid);
    if (ucred)
    {
        kernel_setint(ucred + KERNEL_OFFSET_UCRED_CR_UID, 0);
        kernel_setint(ucred + KERNEL_OFFSET_UCRED_CR_RUID, 0);
        kernel_setint(ucred + KERNEL_OFFSET_UCRED_CR_SVUID, 0);
        kernel_setint(ucred + KERNEL_OFFSET_UCRED_CR_RGID, 0);
    }

    // 3) fuga dal jail: root dir e jail dir del processo -> root vnode reale
    const intptr_t fd = kernel_get_proc_filedesc(pid);
    const intptr_t root = kernel_get_root_vnode();
    if (fd && root)
    {
        kernel_setlong(fd + KERNEL_OFFSET_FILEDESC_FD_RDIR, root);
        // fd_jdir segue fd_rdir (puntatori consecutivi in filedesc)
        kernel_setlong(fd + KERNEL_OFFSET_FILEDESC_FD_RDIR + 8, root);
    }

    // verifica: /data ora deve risultare leggibile
    return ::access("/data", R_OK) == 0;
}

#endif // PSPLAY_CONSOLE
} // namespace psplay
