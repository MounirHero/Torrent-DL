/* PS Play v1.005: host front-end of the SAME code the app uses (src/ppcore/pp_ufs2_*.c), for tests and PC use.
 *   mkffpkg <source> <out.ffpkg> [--title-id ID] [--volname NAME] [--fpg N]     folder/exFAT/UFS2/PFS -> UFS2
 *   mkffpkg --extract <source> <out_dir> [--title-id ID]                         any of them -> folder */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pp_ufs2.h"
static int prog(void *c, unsigned long long d, unsigned long long t) { (void)c; static int last = -1; int p = t ? (int)(d * 100 / t) : 100; if (p / 10 != last) { last = p / 10; fprintf(stderr, "\r%3d%%", p); } return 0; }
static const char *kname(int k) { switch (k) { case PP_IMG_FOLDER: return "folder"; case PP_IMG_EXFAT: return "exFAT"; case PP_IMG_UFS2: return "UFS2";
    case PP_IMG_PFS: return "PFS"; case PP_IMG_PFS_EXFAT: return "PFS(exFAT)"; case PP_IMG_PFS_UFS2: return "PFS(UFS2)"; default: return "?"; } }
static void bp_print(const struct pp_bp_report *r)
{
    printf("backport: %d executables, %d to lower, %d already low enough, %d without param, %d encrypted, %d unreadable\n",
           r->execs, r->need, r->ok_already, r->no_param, r->encrypted, r->unreadable);
    if (r->fakelib_added || r->fakelib_skipped || r->retargets || r->tls_fixed || r->tls_done || r->tls_unknown)
        printf("  fakelibs added %d (lowered %d), skipped %d; import retargets %d; tls-atexit fixed %d, done %d, unknown %d\n",
               r->fakelib_added, r->fakelib_lowered, r->fakelib_skipped, r->retargets, r->tls_fixed, r->tls_done, r->tls_unknown);
    if (r->gp_fixed || r->gp_done || r->gp_unknown || r->sdp_fixed || r->sdp_done || r->sdp_unknown)
        printf("  gamepresets-28 fixed %d, done %d, unknown %d; savedata-prepare fixed %d, done %d, unknown %d\n",
               r->gp_fixed, r->gp_done, r->gp_unknown, r->sdp_fixed, r->sdp_done, r->sdp_unknown);
    if (r->ww_fixed || r->mf_fixed) printf("  wwise-71 configs %d; mapflex-flags sites %d\n", r->ww_fixed, r->mf_fixed);
    if (r->sdm_fixed || r->sdm_done || r->sdm_readonly || r->sdm_unknown)
        printf("  savedata-mount fixed %d, done %d, read-only left %d, not proved %d\n", r->sdm_fixed, r->sdm_done, r->sdm_readonly, r->sdm_unknown);
    if (r->fb_fixed || r->fb_done || r->fb_unknown) printf("  frostbite-8ch fixed %d, done %d, not proved %d\n", r->fb_fixed, r->fb_done, r->fb_unknown);
    printf("  eboot SDK 0x%08X, highest 0x%08X, target 0x%08X; param.json changes %d (sdk %s, required fw %s); fakelib files %d, ampr index %d%s%s\n",
           r->eboot_sdk, r->max_sdk, r->target_ps5, r->param_changes, r->old_sdk, r->old_req, r->fakelibs, r->ampr_index,
           r->problem[0] ? "\n  problem: " : "", r->problem);
}
static int bp_main(int argc, char **argv)
{   /* --bp-analyze FW SRC | --bp-image FW SRC OUT | --bp-folder FW DIR ORIGINALS | --bp-undo DIR ORIGINALS  (FW = 4 or 4.03) */
    char err[300] = ""; struct pp_bp_report r; int maj = 0, min = 0, rc;
    if (getenv("BP_CAP")) pp_bp_set_cap((unsigned)strtoul(getenv("BP_CAP"), NULL, 16));   /* test: the console's own SDK */
    if (strcmp(argv[1], "--bp-undo") && argc > 2) { maj = atoi(argv[2]); const char *d = strchr(argv[2], '.'); if (d) min = atoi(d + 1); }
    if (!strcmp(argv[1], "--bp-analyze") && argc >= 4) rc = pp_backport_analyze(argv[3], maj, min, &r, err, sizeof err);
    else if (!strcmp(argv[1], "--bp-image") && argc >= 5) rc = pp_backport_image(argv[3], argv[4], maj, min, "PSPLAY", getenv("FAKELIBS"), NULL, NULL, &r, err, sizeof err);
    else if (!strcmp(argv[1], "--bp-folder") && argc >= 5) rc = pp_backport_folder(argv[3], argv[4], maj, min, getenv("FAKELIBS"), &r, err, sizeof err);
    else if (!strcmp(argv[1], "--bp-undo") && argc >= 4) { int n = 0; rc = pp_backport_undo(argv[2], argv[3], &n, err, sizeof err); printf("undo: %d files restored\n", n); return rc ? (fprintf(stderr, "error: %s\n", err), 1) : 0; }
    else { fprintf(stderr, "usage: --bp-analyze FW SRC | --bp-image FW SRC OUT | --bp-folder FW DIR ORIGINALS | --bp-undo DIR ORIGINALS\n"); return 2; }
    if (rc) { fprintf(stderr, "error: %s\n", err); if (r.execs) bp_print(&r); return 1; }
    bp_print(&r);
    return 0;
}
int main(int argc, char **argv)
{
    if (argc > 4 && !strcmp(argv[1], "--bp-rules")) {   /* --bp-rules FILE gp|sdp BASEHEX */
        static char out[1 << 20];
        const int which = !strcmp(argv[3], "sdp") ? 1 : !strcmp(argv[3], "mf") ? 2 : !strcmp(argv[3], "ww") ? 3 : !strcmp(argv[3], "sdm") ? 4 : !strcmp(argv[3], "fb") ? 5 : 0;
        const int n = pp_bp_rule_rows(argv[2], which, strtoull(argv[4], NULL, 16), out, sizeof out);
        if (n > 0) fputs(out, stdout);
        return n < 0;
    }
    if (argc > 1 && !strncmp(argv[1], "--bp-", 5)) return bp_main(argc, argv);
    int ex = argc > 1 && !strcmp(argv[1], "--extract"), a0 = ex ? 2 : 1;
    if (argc < a0 + 2) { fprintf(stderr, "usage: %s [--extract] <source> <out> [--title-id ID] [--volname N] [--fpg N]\n", argv[0]); return 2; }
    const char *src = argv[a0], *out = argv[a0 + 1], *tid = NULL, *vol = "PSPLAY"; unsigned long long fpg = 0;
    for (int i = a0 + 2; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--title-id")) tid = argv[i + 1];
        else if (!strcmp(argv[i], "--volname")) vol = argv[i + 1];
        else if (!strcmp(argv[i], "--fpg")) fpg = strtoull(argv[i + 1], NULL, 10);
    }
    char id[32], title[128]; unsigned long long bytes = 0; int files = 0, kind = 0;
    if (pp_ffpkg_probe(src, id, sizeof id, title, sizeof title, &bytes, &files, &kind, getenv("ICON_OUT"), NULL) == 0)
        fprintf(stderr, "source: %s  [%s] %s  %d files, %llu bytes\n", kname(kind), id, title, files, bytes);
    char err[256] = "";
    int rc = ex ? pp_tree_extract(src, out, tid, prog, NULL, err, sizeof err)
                : pp_ffpkg_create(src, out, tid, vol, prog, NULL, fpg, err, sizeof err);
    fprintf(stderr, "\n");
    if (rc) { fprintf(stderr, "error: %s\n", err); return 1; }
    printf("ok: %s\n", out);
    return 0;
}
