# v8.46 (a): the browser scanner reads the memory but finds nothing to read
# Logs of v8.45: the service finds the browser (WebKit PID=132, 90 times) but never logs a "pass="
# or the "memory map not readable" warning. So get_vm_regions() returns NULL/0 regions on every
# pass, and v8.45 treated that as "not readable" and reset the pid - an endless loop, no scan.
# The real reason: the region filter kept only pages with prot & 1 (PROT_READ). On the PS5 the
# browser's data pages are often not directly readable that way, but mdbg_copyout (the jailbreak
# syscall) can read them regardless. Fix:
#  - keep every region with a sensible size, whatever its protection bits (mdbg decides what it can
#    read; unreadable chunks already just fail and are skipped);
#  - tell "map empty" (sysctl gave nothing) apart from "no region passed the filter", and log the
#    counts each pass, so a future log shows exactly what happens;
#  - the memory-map warning no longer fires on a pass that simply read nothing.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/ppcore/pp_browser_cookie.c')
c = rep(c, '''        int prot = *(int *)(raw + off + 64);
        if ((prot & 1) && e > s && e - s <= 512UL * 1024 * 1024) {''', '''        int prot = *(int *)(raw + off + 64);
        /* v8.46: any sized region - mdbg_copyout can read pages that prot & 1 does not cover */
        if (e > s && e - s <= 512UL * 1024 * 1024) {''')
c = rep(c, '''        int rc = 0; vm_region_t *regs = get_vm_regions(pid, &rc);
        if (!regs || rc == 0)
        {
            /* v8.45: memory map not readable (no rights in an app): wait, log once - it used to spin */
            static int warned = 0;
            if (!warned) { warned = 1; BCK_WARN("mappa di memoria di WebKit non leggibile (pid %d): servono i privilegi di un payload", pid); }
            free(regs); pid = -1; sleep(2); continue;
        }
        pass++;
        s_pass_now = pass;''', '''        int rc = 0; vm_region_t *regs = get_vm_regions(pid, &rc);
        if (!regs)
        {
            /* v8.46: the map itself could not be read (sysctl failed) */
            static int warned = 0;
            if (!warned) { warned = 1; BCK_WARN("mappa di memoria di WebKit non leggibile (pid %d): sysctl KERN_PROC_VMMAP fallito", pid); }
            pid = -1; sleep(2); continue;
        }
        if (rc == 0) { free(regs); BCK_LOG("nessuna regione utile nel pid %d (mappa vuota?)", pid); sleep(1); continue; }
        pass++;
        s_pass_now = pass;''')
c = rep(c, '''        if (changed || pass % 10 == 0)
            BCK_LOG("pass=%llu regs=%d bytes=%llu failed=%llu cf=%d bm=%d ua=%d",
                    pass, rc, bytes, failed, s_cf_clearance[0] != 0, s_cf_bm[0] != 0, s_user_agent[0] != 0);''', '''        /* v8.46: every pass logged - bytes read vs failed tells whether mdbg can read the browser */
        BCK_LOG("pass=%llu regs=%d letti=%lluK falliti=%llu cf=%d bm=%d ua=%d link=%d",
                pass, rc, bytes / 1024, failed, s_cf_clearance[0] != 0, s_cf_bm[0] != 0, s_user_agent[0] != 0,
                s_link[0] != 0);''')
save('src/ppcore/pp_browser_cookie.c', c)
print('patch_v846_a_scan_fix: ok')
