# v7.13: build del client torrent (libtransmission 3.00 dell'ELF) e librerie necessarie.
#  - src/vendor/ e' esclusa dalla scansione automatica (come src/emu) e compilata da tr_cc
#    con i flag dell'ELF: gnu11, -include port/trconfig.h, include di libtransmission
#  - nuove librerie statiche PacBrew: libevent (core, extra, pthreads), libcurl, libpsl,
#    libarchive (le altre dipendenze - OpenSSL, lzma, zstd, bz2, iconv - erano gia' collegate)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def rep_file(rel, pairs):
    p = os.path.join(ROOT, rel)
    s = io.open(p, encoding='utf-8').read()
    for old, new in pairs:
        assert s.count(old) == 1, (rel, old[:60], s.count(old))
        s = s.replace(old, new)
    io.open(p, 'w', encoding='utf-8').write(s)

rep_file('tools/build.sh', [
('''        ! -path "$root/src/emu/*" -print0 | sort -z''',
 '''        ! -path "$root/src/emu/*" ! -path "$root/src/vendor/*" -print0 | sort -z'''),
('''    printf '==> [emu] core: GB/GBC, Mega Drive, PS1, NES, SMS/GG, Atari 7800\\n'
fi
''', '''    printf '==> [emu] core: GB/GBC, Mega Drive, PS1, NES, SMS/GG, Atari 7800\\n'
fi

# ---- v7.13: client torrent dell'ELF = libtransmission 3.00 (MIT) + adapter pp_bt_download ----
# Stesse regole del Makefile dell'ELF: tutti i .c di libtransmission tranne
# crypto-utils-fallback.c (crittografia = backend mbedTLS), dht, b64, port PS5.
if [[ -d $root/src/vendor/transmission ]]; then
    tr_root="$root/src/vendor/transmission"
    tr_flags=(-I"$tr_root" -I"$tr_root/libtransmission" -I"$tr_root/port" -I"$root/src"
        -I"$root/src/psplay" -include "$tr_root/port/trconfig.h" "${pacbrew_cflags[@]}")
    for include in "${includes[@]}"; do tr_flags+=("-I$root/$include"); done
    tr_cc() {
        local src="$1"; shift
        local object="$build/obj/$src.o"
        mkdir -p "$(dirname "$object")"
        ninja_inputs=("$root/$src" "$root/tooling/prospero-clang18" "$target_compiler")
        ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" \\
            PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \\
            sh "$root/tooling/prospero-clang18" \\
            -std=gnu11 -O2 -w -ffunction-sections -fdata-sections -fno-omit-frame-pointer \\
            "${tr_flags[@]}" "$@" -MD -MF "$object.d" -c "$root/$src" -o "$object"
        objects+=("$object")
    }
    for f in "$tr_root"/libtransmission/*.c "$tr_root"/dht/*.c "$tr_root"/b64/*.c "$tr_root"/port/*.c; do
        [[ $(basename "$f") == crypto-utils-fallback.c ]] && continue
        tr_cc "src/vendor/transmission/${f#"$tr_root"/}"
    done
    tr_cc src/vendor/ppbt/pp_bt_download.c -I"$root/src/vendor/ppbt"
    printf '==> [torrent] libtransmission 3.00 + pp_bt_download (dall ELF)\\n'
fi
'''),
])

# i moduli C dell'ELF in src/ppcore usano estensioni POSIX/GNU (strcasestr...): si compilano
# in gnu11 come nell'ELF; il resto dell'app resta C11 stretto
rep_file('tools/build.sh', [
('''    if [[ $source == *.c ]]; then standard=-std=c11; else standard=-std=c++20; fi''',
 '''    if [[ $source == *.c ]]; then standard=-std=c11; else standard=-std=c++20; fi
    [[ $source != src/ppcore/*.c ]] || standard=-std=gnu11 # v7.13: come nell'ELF'''),
])

rep_file('Makefile', [
('''\t$(PACBREW_SYSROOT)/lib/libiconv.a $(PACBREW_SYSROOT)/lib/libdht.a \\
\t$(APP_STATIC_ARCHIVES))''', '''\t$(PACBREW_SYSROOT)/lib/libiconv.a $(PACBREW_SYSROOT)/lib/libdht.a \\
\t$(PACBREW_SYSROOT)/lib/libevent_core.a $(PACBREW_SYSROOT)/lib/libevent_extra.a \\
\t$(PACBREW_SYSROOT)/lib/libevent_pthreads.a $(PACBREW_SYSROOT)/lib/libcurl.a \\
\t$(PACBREW_SYSROOT)/lib/libpsl.a $(PACBREW_SYSROOT)/lib/libarchive.a \\
\t$(APP_STATIC_ARCHIVES))'''),
])
print('patch_v713_a_build: ok')
