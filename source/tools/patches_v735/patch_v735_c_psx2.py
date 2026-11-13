# v7.35: PS1 - core PCSX-ReARMed aggiornato (emu/psx2, come la build finale dell'ELF v101.120)
# La build nativa compilava ancora il vecchio core emu/psx, senza psxmem.c (non compilava:
# include di lightrec assente), con funzioni di memoria vuote al suo posto: il PS1 non poteva
# funzionare. L'ELF compilava emu/psx2: re-port pulito di PCSX-ReARMed upstream + CHD.
#  - copia di emu/psx2 dai sorgenti dell'ELF
#  - build.sh: il PS1 compila psx2 (core completo con psxmem.c, GPU, SPU, frontend, CHD via
#    libchdr/lzma/zstd) con l'INTERPRETE: niente JIT lightrec (richiede memoria eseguibile,
#    rischioso in un'app PPSA; la CPU della PS5 basta per il PS1 interpretato)
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
ELF = '/home/claude/elf/psplay/emu/psx2'
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

dst = os.path.join(ROOT, 'src/emu/psx2')
if os.path.isdir(dst):
    shutil.rmtree(dst)
shutil.copytree(ELF, dst)

b = load('tools/build.sh')
a = b.index('    # PlayStation 1 (PCSX-ReARMed, interpreter)')
e = b.index('    # NES (fceumm) con rinomina simboli libretro', a)
b = b[:a] + r'''    # PlayStation 1: PCSX-ReARMed upstream (emu/psx2, v7.35 come l'ELF v101.120), interprete + CHD
    psx_flags=(-DEMU_HAVE_PSX=1 -DBUILTIN_GPU_PEOPS -DREARMED -DDRC_DISABLE -DLIGHTREC_CUSTOM_MAP=0
        -DHAVE_CHD -DCHDR_SYSTEM_ZLIB
        -I"$root/src/emu/psx2" -I"$root/src/emu/psx2/include" -I"$root/src/emu/psx2/libpcsxcore"
        -I"$root/src/emu/psx2/plugins/gpulib" -I"$root/src/emu/psx2/plugins/dfxvideo"
        -I"$root/src/emu/psx2/plugins/dfsound" -I"$root/src/emu/psx2/plugins/cdrcimg"
        -I"$root/src/emu/psx2/frontend" -I"$root/src/emu/psx2/deps/libretro-common/include"
        -I"$root/src/emu/psx2/deps/lightrec" -I"$root/src/emu/psx2/include/lightrec"
        -I"$root/src/emu/psx2/deps/libchdr/include"
        -I"$root/src/emu/psx2/deps/libchdr/deps/lzma-26.02/include"
        -I"$root/src/psplay/zlib")
    for src in cdriso cdrom-async cdrom cheat database decode_xa gte gte_nf gte_divider gpu mdec misc \
               plugins ppf psxbios psxcommon psxcounters psxdma psxevents psxhw psxinterpreter psxmem \
               r3000a sio spu; do
        emu_cc "src/emu/psx2/libpcsxcore/$src.c" "${psx_flags[@]}"
    done
    emu_cc src/emu/psx2/plugins/gpulib/gpu.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/plugins/gpulib/vout_pl.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/plugins/dfxvideo/gpulib_if.c "${psx_flags[@]}"
    for src in dma freeze registers spu xa; do
        emu_cc "src/emu/psx2/plugins/dfsound/$src.c" "${psx_flags[@]}"
    done
    emu_cc src/emu/psx2/frontend/libretro.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/frontend/frontend_stub.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/psx_glue.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/psx_stubs.c "${psx_flags[@]}"
    for src in libchdr_bitstream libchdr_cdrom libchdr_chd libchdr_codec_avhuff libchdr_codec_cdfl \
               libchdr_codec_cdlz libchdr_codec_cdzl libchdr_codec_cdzs libchdr_codec_flac \
               libchdr_codec_huff libchdr_codec_lzma libchdr_codec_zlib libchdr_codec_zstd \
               libchdr_flac libchdr_huffman; do
        emu_cc "src/emu/psx2/deps/libchdr/src/$src.c" "${psx_flags[@]}"
    done
    emu_cc src/emu/psx2/deps/libchdr/deps/lzma-26.02/src/LzmaDec.c "${psx_flags[@]}"
    emu_cc src/emu/psx2/deps/libchdr/deps/zstd-1.5.7/zstddeclib.c "${psx_flags[@]}"
''' + b[e:]
save('tools/build.sh', b)
print('patch_v735_c_psx2: ok')
