# Wine per PS5 — come ricostruire (tappa 3)

Wine 11.19. Servono: m4, bison, flex (compilati da sorgente), e dal nostro kit
`prospero-clang` (parte Unix) più `clang` + `lld-link` (parte Windows/PE).

```sh
# 1) strumenti nativi di Wine (widl, wrc, winebuild) per il PC
mkdir native && cd native
../wine-master/configure --enable-win64 --without-mingw --without-x ... --disable-tests
# 2) Wine per la PS5
mkdir build && cd build
../wine-master/configure \
  --host=x86_64-unknown-freebsd14 --build=x86_64-pc-linux-gnu \
  --with-wine-tools=../native --with-mingw=clang \
  CC=$PS5_PAYLOAD_SDK/bin/prospero-clang CFLAGS=-Wno-error \
  --enable-win64 --without-x --without-opengl ... --disable-tests
make -j4 dlls/ntdll/ntdll.so server/wineserver loader/wine
```

Note che hanno sbloccato la compilazione:
- `--host=...freebsd14`: il sistema della PS5 deriva da FreeBSD; con quel valore Wine usa i
  percorsi giusti.
- `--with-mingw=clang`: Wine accetta clang come compilatore dei moduli Windows. Serve però che
  `lld-link` e `llvm-dlltool` esistano nel PATH (bastano collegamenti a `lld` e `llvm-ar`).
- `-mabi=ms` non esiste in clang: va evitata la strada "senza mingw", che lo richiede.
- `dlls/ntdll/unix/ps5_compat.c` (qui accanto) va aggiunto a `dlls/ntdll/Makefile.in` subito
  dopo `unix/process.c`. Copre i 11 simboli che la PS5 non espone:
  `amd64_{set,get}_gsbase`, `amd64_{set,get}_fsbase` (tramite `sysarch`, con la chiamata di
  sistema diretta come riserva), `getfsent` e compagne (`/etc/fstab` non esiste),
  `_Unwind_Find_FDE`, `__dlopen`/`__dlsym`/`__dlclose`/`__dlerror`/`__dladdr` e
  `kernel_mprotect`.

Risultato: `ntdll.so` (940 KB), `wineserver` (1,1 MB), `wine` (128 KB), **senza simboli
irrisolti** fuori dall'SDK della PS5.
