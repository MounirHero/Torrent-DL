# Wine per PS5 — stato (tappa 3)

## Costruito e collegato per la PS5
| File | Dimensione | Cos'è |
|---|---|---|
| `lib/ntdll.so` | 940 KB | cuore di Wine, parte Unix (con lo strato PS5) |
| `lib/wineserver.so` | 1,1 MB | wineserver come **libreria**, per girare in un thread |
| `bin/wine` | 128 KB | caricatore |
| `bin/wineserver` | 1,1 MB | server come processo (non usabile sulla PS5, per riferimento) |
| `x86_64-windows/ntdll.dll` | 3,2 MB | moduli Windows veri (formato PE), costruiti con clang |
| `x86_64-windows/kernel32.dll` | 1,6 MB | |
| `x86_64-windows/kernelbase.dll` | 3,9 MB | |
| `x86_64-windows/wineboot.exe`, `cmd.exe` | 0,6 + 0,8 MB | |

Nessun simbolo irrisolto fuori dall'SDK della PS5.

## Modifiche al sorgente di Wine (3 file)
1. `dlls/ntdll/unix/ps5_compat.c` (nuovo): i 17 simboli che la PS5 non espone —
   `amd64_{set,get}_{gs,fs}base` tramite `sysarch` (con la chiamata di sistema diretta come
   riserva), `getfsent` e compagne, `_Unwind_Find_FDE`, `__dlopen`/`__dlsym`/`__dlclose`/
   `__dlerror`/`__dladdr`, `kernel_mprotect` — più l'avvio di wineserver in un thread.
2. `server/main.c`: aggiunta `wineserver_thread_main()`, cioè la stessa sequenza di avvio di
   `main()` senza lettura delle opzioni e sempre in primo piano, così il server non prova a
   sdoppiarsi (sulla PS5 non si possono creare processi).
3. `dlls/ntdll/unix/loader.c`: `start_server()` sulla PS5 avvia il thread invece del processo.

La macro da usare per la PS5 è `__PROSPERO__` (non `__PS5__`), e il sistema si dichiara
`__FreeBSD__ 9`.

## Scoperte che valgono per tutto il porting
- Le librerie nostre si caricano, **ma il nome interno deve essere un percorso assoluto**
  (`-Wl,-soname=/data/ps_play/wine/lib/wineserver.so`): è così che il caricatore della PS5
  risolve le dipendenze (vedi l'esempio `hello_so` dell'SDK).
- Wine accetta **clang** come compilatore dei moduli Windows; bastano `lld-link` e
  `llvm-dlltool` nel PATH (collegamenti a `lld` e `llvm-ar`).

## Cosa manca per il primo avvio sulla console
- Il prefisso Windows (cartelle, registro) creato da `wineboot`.
- Verificare che il caricatore della PS5 accetti `ntdll.so` e le sue dipendenze.
- Molte funzioni di sistema che Wine si aspetta potrebbero comportarsi diversamente: è
  prevedibile una serie di correzioni guidate dai log.
