# v8.84 (a): new emulator cores - Genesis Plus GX (Mega Drive, Master System, Game Gear) and Gambatte (Game Boy / Color).
#  Sources: tools/cores/gpgx-src.tar.gz and gambatte-src.tar.gz (trimmed from the user's uploads), unpacked to src/emu/.
#  - Genesis Plus GX: its libretro frontend, retro_* renamed gpgx_retro_*; merged into one object (ld -r) and every symbol
#    but the 25 gpgx_retro_* made local (llvm-objcopy --keep-global-symbols; -fvisibility=hidden does not work here: the
#    PS5 wrapper's -fvisibility-nodllstorageclass=default keeps everything visible): it shares 116 global names with
#    the other cores (Z80, bitmap, input... with SMS Plus) and 32 with the app (zlib), and the final link uses
#    --allow-multiple-definition, which would silently pick one copy. Glue: src/emu/gpgx_glue.c.
#  - Gambatte: libgambatte (C++, namespace gambatte) through its GB class; glue src/emu/gambatte_glue.cpp. Save states
#    for the Game Boy (fixGB had none); battery saves in the same folder and name as fixGB.
#  - emu_core.c picks the core when a game starts (g_core_kind: 0 the current cores, 1 Genesis Plus GX, 2 Gambatte).
#  - Settings > System > Developer > "New emulator cores" (on by default; off = the previous cores, as a fallback);
#    config/emu_cores.txt, applies from the next game.
import io, os, shutil, tarfile
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
for name in ('gpgx', 'gambatte'):
    dst = os.path.join(ROOT, 'src/emu', name)
    if os.path.isdir(dst): shutil.rmtree(dst)
    with tarfile.open(os.path.join(ROOT, 'tools/cores', name + '-src.tar.gz')) as t:
        t.extractall(os.path.join(ROOT, 'src/emu'))
io.open(os.path.join(ROOT, 'src/emu/gpgx/gpgx_config.h'), 'w').write('''/* v8.84: Genesis Plus GX build settings (the libretro build's, little-endian x86-64, RGB565 output) */
#ifndef GPGX_CONFIG_H
#define GPGX_CONFIG_H
#define INLINE static inline
#endif
''')
for f in ('gpgx_glue.c', 'gambatte_glue.cpp'):
    shutil.copy(os.path.join(HERE, 'files', f), os.path.join(ROOT, 'src/emu', f))
# ---- emu_core.h / emu_core.c
h = load('src/emu/emu_core.h')
h = rep(h, '''int emu_audio_pull(int16_t *dst, int max_frames);''', '''int emu_audio_pull(int16_t *dst, int max_frames);
/* v8.84: new cores (Genesis Plus GX for MD/SMS/GG, Gambatte for GB) - 1 on (default), 0 the previous cores */
int emu_new_cores(void);
void emu_set_new_cores(int on);''')
save('src/emu/emu_core.h', h)
c = load('src/emu/emu_core.c')
c = rep(c, '''#include "sms/sms_glue.h"''', '''#include "sms/sms_glue.h"
/* ---- v8.84: new cores, chosen when a game starts ---- */
extern int gpgx_glue_init(void);
extern int gpgx_glue_load_game(const char *path);
extern int gpgx_glue_is_loaded(void);
extern void gpgx_glue_run_frame(void);
extern void gpgx_glue_shutdown(void);
extern int emu_gpgx_audio_pull(int16_t *dst, int max_frames);
extern size_t gpgx_retro_serialize_size(void);
extern bool gpgx_retro_serialize(void *data, size_t size);
extern bool gpgx_retro_unserialize(const void *data, size_t size);
extern int gbt_glue_init(void);
extern int gbt_load_rom(const char *path);
extern int gbt_is_loaded(void);
extern void gbt_run_frame(void);
extern void gbt_glue_shutdown(void);
extern int emu_gbt_audio_pull(int16_t *dst, int max_frames);
extern int gbt_state_file(const char *path, int save);
static int g_new_cores = -1;
static int g_core_kind = 0; /* 0 the previous cores, 1 Genesis Plus GX, 2 Gambatte */
void emu_set_new_cores(int on) { g_new_cores = on ? 1 : 0; }
int emu_new_cores(void)
{
    if (g_new_cores < 0) {
        g_new_cores = 1;
        FILE *f = fopen("/data/ps_play/config/emu_cores.txt", "rb");
        if (f) { if (fgetc(f) == '0') g_new_cores = 0; fclose(f); }
    }
    return g_new_cores;
}
static int emu_kind_for(EmuSystem s)
{
    if (!emu_new_cores()) return 0;
    if (s == EMU_SYS_MD || s == EMU_SYS_SMS || s == EMU_SYS_GG) return 1;
    if (s == EMU_SYS_GB) return 2;
    return 0;
}''')
c = rep(c, '''    /* Inizializza i callback del glue layer.''', '''    g_core_kind = emu_kind_for(sys); /* v8.84 */
    if (g_core_kind) {
        if (g_core_kind == 1) gpgx_glue_init(); else gbt_glue_init();
        { extern void pp_log_write(const char*, const char*, const char*, ...);
          pp_log_write("emulatori", __func__, "core per %s: %s", g_emu_info[sys].sys_name, g_core_kind == 1 ? "Genesis Plus GX" : "Gambatte"); }
        return 0;
    }
    /* Inizializza i callback del glue layer.''')
c = rep(c, '''void emu_core_deinit(void) {''', '''void emu_core_deinit(void) {
    if (g_core_kind) { /* v8.84 */
        if (g_core_kind == 1) gpgx_glue_shutdown(); else gbt_glue_shutdown();
        g_core_kind = 0;
        g_emu_current_sys = EMU_SYS_NONE;
        memset(g_emu_screen, 0, sizeof(g_emu_screen));
        g_emu_fb_w = 0; g_emu_fb_h = 0;
        return;
    }''')
c = rep(c, '''    int ok = 0;
#ifdef EMU_HAVE_GB''', '''    int ok = 0;
    if (g_core_kind) { /* v8.84 */
        ok = g_core_kind == 1 ? (gpgx_glue_load_game(path) == 0) : gbt_load_rom(path);
        goto loaded;
    }
#ifdef EMU_HAVE_GB''')
c = rep(c, '''#ifdef EMU_HAVE_A78
    if (g_emu_current_sys == EMU_SYS_A7800)
        ok = (a78_glue_load_game(path) == 0);
#endif
    { extern void pp_log_write''', '''#ifdef EMU_HAVE_A78
    if (g_emu_current_sys == EMU_SYS_A7800)
        ok = (a78_glue_load_game(path) == 0);
#endif
loaded:
    { extern void pp_log_write''')
c = rep(c, '''int emu_rom_loaded(void) {''', '''int emu_rom_loaded(void) {
    if (g_core_kind) return g_core_kind == 1 ? gpgx_glue_is_loaded() : gbt_is_loaded(); /* v8.84 */''')
c = rep(c, '''    g_emu_frame_count++;''', '''    g_emu_frame_count++;
    if (g_core_kind == 1) { gpgx_glue_run_frame(); return; } /* v8.84: the glue writes g_emu_screen */
    if (g_core_kind == 2) { gbt_run_frame(); return; }''')
c = rep(c, '''    if (g_emu_current_sys == EMU_SYS_NONE || !dst || max_frames <= 0) return 0;''', '''    if (g_emu_current_sys == EMU_SYS_NONE || !dst || max_frames <= 0) return 0;
    if (g_core_kind == 1) return emu_gpgx_audio_pull(dst, max_frames); /* v8.84 */
    if (g_core_kind == 2) return emu_gbt_audio_pull(dst, max_frames);''')
old = '''    emu_state_path(path, sizeof(path), rom_path, slot);
    switch (g_emu_current_sys) {'''
assert c.count(old) == 2, c.count(old)
c = c.replace(old, '''    emu_state_path(path, sizeof(path), rom_path, slot);
    if (g_core_kind == 1) return libretro_state_file(path, 1, gpgx_retro_serialize_size, gpgx_retro_serialize, gpgx_retro_unserialize); /* v8.84 */
    if (g_core_kind == 2) return gbt_state_file(path, 1);
    switch (g_emu_current_sys) {''', 1)
c = c.replace(old, '''    emu_state_path(path, sizeof(path), rom_path, slot);
    if (g_core_kind == 1) return libretro_state_file(path, 0, gpgx_retro_serialize_size, gpgx_retro_serialize, gpgx_retro_unserialize); /* v8.84 */
    if (g_core_kind == 2) return gbt_state_file(path, 0);
    switch (g_emu_current_sys) {''', 1)
save('src/emu/emu_core.c', c)
# ---- tools/build.sh
b = load('tools/build.sh')
b = rep(b, '''    # Game Boy / Color (gambatte)''', '''    # v8.84: Genesis Plus GX (MD / SMS / GG). Its libretro frontend with retro_* renamed gpgx_retro_*, merged into one object
    # where only the gpgx_retro_* functions stay global: it shares global names with SMS Plus, the other cores and the app's
    # zlib, and the final link takes the first definition of a duplicate without a word. (Not -fvisibility=hidden: the PS5
    # wrapper's -fvisibility-nodllstorageclass=default overrides it.)
    gp=src/emu/gpgx
    gpgx_flags=(-DEMU_HAVE_GPGX=1 -include "$root/$gp/gpgx_config.h" -D__LIBRETRO__
        -DUSE_LIBTREMOR -DUSE_16BPP_RENDERING -DFRONTEND_SUPPORTS_RGB565 -DM68K_OVERCLOCK_SHIFT=20 -DZ80_OVERCLOCK_SHIFT=20
        -DHAVE_YM3438_CORE -DHAVE_OPLL_CORE -DLSB_FIRST -DBYTE_ORDER=LITTLE_ENDIAN -DMAXROMSIZE=33554432 -DHAVE_ZLIB
        -Dflac_max=MAX -Dflac_min=MIN -Dfseeko=fseek -Dftello=ftell)
    for d in core core/z80 core/m68k core/ntsc core/sound core/sound/minimp3 core/input_hw core/cd_hw core/cart_hw \\
             core/cart_hw/svp core/sound/tremor core/cd_hw/libchdr/deps/zlib-1.3.1 libretro libretro/libretro-common/include; do
        gpgx_flags+=(-I"$root/$gp/$d")
    done
    for f in "${emu_api[@]}"; do gpgx_flags+=("-D$f=gpgx_$f"); done
    gpgx_objs=()
    gp_saved_inputs=("${ninja_inputs[@]}")
    ninja_inputs=()
    for f in $(cd "$root" && ls $gp/core/*.c $gp/core/z80/*.c $gp/core/m68k/*.c $gp/core/ntsc/*.c $gp/core/sound/*.c \\
               $gp/core/sound/minimp3/*.c $gp/core/input_hw/*.c $gp/core/cd_hw/*.c $gp/core/cart_hw/*.c \\
               $gp/core/cart_hw/svp/*.c $gp/core/sound/tremor/*.c) \\
             $gp/libretro/libretro-common/streams/file_stream.c $gp/libretro/libretro-common/streams/file_stream_transforms.c \\
             $gp/libretro/libretro-common/compat/fopen_utf8.c $gp/libretro/libretro-common/compat/compat_strl.c \\
             $gp/libretro/libretro-common/encodings/encoding_utf.c $gp/libretro/libretro-common/vfs/vfs_implementation.c \\
             $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/adler32.c $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/inffast.c \\
             $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/inflate.c $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/inftrees.c \\
             $gp/core/cd_hw/libchdr/deps/zlib-1.3.1/zutil.c $gp/libretro/libretro.c $gp/libretro/scrc32.c; do
        object="$build/obj/$f.o"
        mkdir -p "$(dirname "$object")"
        ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \\
            sh "$root/tooling/prospero-clang18" -std=gnu11 -O2 -w -fPIC -ffunction-sections -fdata-sections \\
            "${gpgx_flags[@]}" -MD -MF "$object.d" -c "$root/$f" -o "$object"
        gpgx_objs+=("$object")
    done
    mkdir -p "$build/obj/src/emu"
    gp_keep="$build/obj/src/emu/gpgx_keep.txt"
    for f in "${emu_api[@]}"; do printf 'gpgx_%s\\n' "$f"; done > "$gp_keep.new"
    cmp -s "$gp_keep.new" "$gp_keep" 2>/dev/null && rm -f "$gp_keep.new" || mv -f "$gp_keep.new" "$gp_keep"
    ninja_inputs=("${gpgx_objs[@]}" "$gp_keep")
    ninja_edge LD "$build/obj/src/emu/gpgx_core.o" bash -c '"$1" -r -o "$2.tmp" "${@:5}" && "$3" --keep-global-symbols="$4" "$2.tmp" "$2" && rm -f "$2.tmp"' \\
        bash "$sdk_root/bin/ld.lld" "$build/obj/src/emu/gpgx_core.o" "$sdk_root/bin/llvm-objcopy" "$gp_keep" "${gpgx_objs[@]}"
    ninja_inputs=("${gp_saved_inputs[@]}")
    objects+=("$build/obj/src/emu/gpgx_core.o")
    emu_cc src/emu/gpgx_glue.c -I"$root/src/emu" -I"$root/$gp/libretro/libretro-common/include"
    # v8.84: Gambatte (Game Boy / Color), libgambatte C++ (namespace gambatte) + its glue
    gbt_flags=(-std=c++11 -DHAVE_STDINT_H -I"$root/src/emu" -I"$root/src/emu/gambatte/libgambatte/include"
        -I"$root/src/emu/gambatte/libgambatte/src" -I"$root/src/emu/gambatte/common")
    for f in $(cd "$root" && ls src/emu/gambatte/libgambatte/src/*.cpp src/emu/gambatte/libgambatte/src/mem/*.cpp \\
               src/emu/gambatte/libgambatte/src/sound/*.cpp src/emu/gambatte/libgambatte/src/video/*.cpp \\
               src/emu/gambatte/libgambatte/src/file/file.cpp 2>/dev/null); do
        emu_cc "$f" "${gbt_flags[@]}"
    done
    emu_cc src/emu/gambatte_glue.cpp "${gbt_flags[@]}"
    # Game Boy / Color (gambatte)''')
save('tools/build.sh', b)
# ---- settings: row 89, Developer subpage
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            {T("High contrast", "Alto contrasto"), &tool_row_, 0, 0, kJbNames},                                // v8.82''', '''            {T("High contrast", "Alto contrasto"), &tool_row_, 0, 0, kJbNames},                                // v8.82
            {T("New emulator cores (Genesis Plus GX, Gambatte)", "Nuovi core emulatori (Genesis Plus GX, Gambatte)"), &tool_row_, 0, 0, kJbNames}, // v8.84''')
s = rep(s, '''        {17, 27, 29, -1}};                  // 120 Developer''', '''        {17, 27, 29, 89, -1}};              // 120 Developer (v8.84: + new emulator cores)''')
s = rep(s, '''        Row rows[89]; // v8.10..v8.72 + v8.82: high contrast''', '''        Row rows[90]; // v8.10..v8.72 + v8.82: high contrast + v8.84: emulator cores''')
s = rep(s, '''        rows[88] = {T("High contrast", "Alto contrasto"), ""}; // v8.82 (ON/OFF pill)''', '''        rows[89] = {T("New emulator cores (Genesis Plus GX, Gambatte)", "Nuovi core emulatori (Genesis Plus GX, Gambatte)"), ""}; // v8.84
        std::snprintf(rows[89].value, 32, "%s", kOnOff[emu_new_cores() ? 1 : 0]);
        rows[89].toggle = emu_new_cores() ? 1 : 0;
        rows[88] = {T("High contrast", "Alto contrasto"), ""}; // v8.82 (ON/OFF pill)''')
s = rep(s, '''            else if (settings_sel_ == 88)                               // v8.82: high contrast''', '''            else if (settings_sel_ == 89)                               // v8.84: new emulator cores
            {
                const int on = emu_new_cores() ? 0 : 1;
                emu_set_new_cores(on);
                ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
                if (FILE *cf = std::fopen(psplay::dp("/data/ps_play/config/emu_cores.txt"), "wb")) { std::fprintf(cf, "%d\\n", on); std::fclose(cf); }
                store_note_ = on ? T("New cores from the next game: Genesis Plus GX and Gambatte", "Nuovi core dal prossimo gioco: Genesis Plus GX e Gambatte")
                                 : T("Previous cores from the next game", "Core precedenti dal prossimo gioco");
                feedback.play(audio::Cue::toggle, 0.85f);
            }
            else if (settings_sel_ == 88)                               // v8.82: high contrast''')
save('src/concepts/psplay.cpp', s)
print('patch_v884_a_cores: ok')
