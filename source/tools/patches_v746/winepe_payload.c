/* PS Play - tappa 2 del porting di Wine: caricatore di programmi Windows (PE) su PS5.
 *
 * Carica un .exe a 64 bit e lo esegue nel processo del payload:
 *   - riserva l'immagine in memoria JIT (due mappature: una scrivibile, una eseguibile);
 *   - copia intestazioni e sezioni;
 *   - applica le RILOCAZIONI (l'immagine non va all'indirizzo preferito);
 *   - risolve le IMPORTAZIONI verso funzioni dell'ospite (la nostra finta PSPLAY.DLL);
 *   - verifica che il codice sia visibile dalla mappatura eseguibile e chiama il punto
 *     d'ingresso, usando la convenzione di chiamata Windows.
 *
 * Risultati in /data/ps_play/logs/winepe.log. Senza argomenti carica i due file di prova in
 * /data/ps_play/wine/ (test1.exe, test2.exe).
 */
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define PROT_CPU_READ 0x01
#define PROT_CPU_WRITE 0x02
#define PROT_CPU_EXEC 0x04

extern int sceKernelJitCreateSharedMemory(int flags, size_t size, int prot, int *handle);
extern int sceKernelJitCreateAliasOfSharedMemory(int handle, int prot, int *alias);

static FILE *g_log;
static void L(const char *fmt, ...)
{
    char b[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    printf("[winepe] %s\n", b);
    fflush(stdout);
    if (g_log)
    {
        fprintf(g_log, "%s\n", b);
        fflush(g_log);
    }
}

/* ---- strutture PE (solo i campi che servono) ---- */
#pragma pack(push, 1)
typedef struct
{
    uint16_t Machine, NumberOfSections;
    uint32_t TimeDateStamp, PointerToSymbolTable, NumberOfSymbols;
    uint16_t SizeOfOptionalHeader, Characteristics;
} coff_t;
typedef struct
{
    uint32_t VirtualAddress, Size;
} dir_t;
typedef struct
{
    uint16_t Magic;
    uint8_t MajorLinkerVersion, MinorLinkerVersion;
    uint32_t SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData, AddressOfEntryPoint, BaseOfCode;
    uint64_t ImageBase;
    uint32_t SectionAlignment, FileAlignment;
    uint16_t MajorOperatingSystemVersion, MinorOperatingSystemVersion, MajorImageVersion, MinorImageVersion,
        MajorSubsystemVersion, MinorSubsystemVersion;
    uint32_t Win32VersionValue, SizeOfImage, SizeOfHeaders, CheckSum;
    uint16_t Subsystem, DllCharacteristics;
    uint64_t SizeOfStackReserve, SizeOfStackCommit, SizeOfHeapReserve, SizeOfHeapCommit;
    uint32_t LoaderFlags, NumberOfRvaAndSizes;
    dir_t Directory[16];
} opt64_t;
typedef struct
{
    char Name[8];
    uint32_t VirtualSize, VirtualAddress, SizeOfRawData, PointerToRawData, PointerToRelocations,
        PointerToLinenumbers;
    uint16_t NumberOfRelocations, NumberOfLinenumbers;
    uint32_t Characteristics;
} sect_t;
typedef struct
{
    uint32_t OriginalFirstThunk, TimeDateStamp, ForwarderChain, Name, FirstThunk;
} impdesc_t;
#pragma pack(pop)

/* ---- funzioni dell'ospite esposte ai programmi Windows (finta PSPLAY.DLL) ----
 *
 * Windows e il sistema della PS5 passano gli argomenti in registri diversi (Windows: rcx, rdx,
 * r8, r9; qui: rdi, rsi, rdx, rcx) e Windows pretende che rsi e rdi siano conservati. Fra i due
 * mondi stanno quindi dei ponti in assembly. */
void host_pp_print(const char *s)
{
    L("   [dal programma Windows] %s", s ? s : "(nullo)");
}
uint32_t host_GetTickCount(void)
{
    return 0x1234;
}

__asm__(".text\n"
        ".globl win_pp_print\n"
        "win_pp_print:\n"
        "  push %rsi\n  push %rdi\n"
        "  mov %rcx, %rdi\n  mov %rdx, %rsi\n  mov %r8, %rdx\n  mov %r9, %rcx\n"
        "  sub $8, %rsp\n"   /* pila a 16 byte al momento della chiamata */
        "  call host_pp_print\n"
        "  add $8, %rsp\n"
        "  pop %rdi\n  pop %rsi\n  ret\n"
        ".globl win_GetTickCount\n"
        "win_GetTickCount:\n"
        "  push %rsi\n  push %rdi\n"
        "  sub $8, %rsp\n"
        "  call host_GetTickCount\n"
        "  add $8, %rsp\n"
        "  pop %rdi\n  pop %rsi\n  ret\n"
        /* chiama codice Windows: 32 byte di "shadow space", pila allineata, rsi/rdi salvati */
        ".globl call_win_entry\n"
        "call_win_entry:\n"
        "  push %rbp\n  mov %rsp, %rbp\n  push %rsi\n  push %rdi\n  push %rbx\n"
        "  mov %rdi, %rax\n"
        "  sub $0x28, %rsp\n"
        "  call *%rax\n"
        "  add $0x28, %rsp\n"
        "  pop %rbx\n  pop %rdi\n  pop %rsi\n  pop %rbp\n  ret\n");

extern void win_pp_print(void);
extern void win_GetTickCount(void);
extern int call_win_entry(void *fn);

static const struct
{
    const char *name;
    void *fn;
} g_host[] = {{"pp_print", (void *)win_pp_print}, {"GetTickCount", (void *)win_GetTickCount}};

static int load_and_run(const char *path)
{
    L("---- carico %s ----", path);
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        L("   impossibile aprire (errno %d)", errno);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    const long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *raw = malloc((size_t)fsz);
    if (!raw || fread(raw, 1, (size_t)fsz, f) != (size_t)fsz)
    {
        fclose(f);
        free(raw);
        L("   lettura fallita");
        return -1;
    }
    fclose(f);

    if (fsz < 0x40 || raw[0] != 'M' || raw[1] != 'Z')
    {
        L("   non e' un file MZ");
        free(raw);
        return -1;
    }
    const uint32_t pe_off = *(uint32_t *)(raw + 0x3C);
    if (pe_off + 4 + sizeof(coff_t) + sizeof(opt64_t) > (uint32_t)fsz || memcmp(raw + pe_off, "PE\0\0", 4) != 0)
    {
        L("   firma PE assente");
        free(raw);
        return -1;
    }
    const coff_t *coff = (const coff_t *)(raw + pe_off + 4);
    const opt64_t *opt = (const opt64_t *)(raw + pe_off + 4 + sizeof(coff_t));
    if (coff->Machine != 0x8664 || opt->Magic != 0x20B)
    {
        L("   non e' x86-64 (macchina %04x, magic %03x)", coff->Machine, opt->Magic);
        free(raw);
        return -1;
    }
    L("   PE valido: %u sezioni, immagine %u KB, entry rva %#x, base preferita %#llx", coff->NumberOfSections,
      opt->SizeOfImage / 1024, opt->AddressOfEntryPoint, (unsigned long long)opt->ImageBase);

    /* memoria dell'immagine: JIT, due mappature */
    const size_t img = (opt->SizeOfImage + 0x3FFF) & ~(size_t)0x3FFF;
    int hx = -1, hw = -1;
    if (sceKernelJitCreateSharedMemory(0, img, PROT_CPU_READ | PROT_CPU_WRITE | PROT_CPU_EXEC, &hx) != 0 ||
        sceKernelJitCreateAliasOfSharedMemory(hx, PROT_CPU_READ | PROT_CPU_WRITE, &hw) != 0)
    {
        L("   memoria JIT non ottenuta");
        free(raw);
        return -1;
    }
    unsigned char *px = mmap(0, img, PROT_READ | PROT_EXEC, MAP_SHARED, hx, 0);
    unsigned char *pw = mmap(0, img, PROT_READ | PROT_WRITE, MAP_SHARED, hw, 0);
    if (px == MAP_FAILED || pw == MAP_FAILED || px == pw)
    {
        L("   mappature non valide (eseguibile=%p scrivibile=%p)", (void *)px, (void *)pw);
        free(raw);
        return -1;
    }
    L("   immagine mappata: eseguibile=%p scrivibile=%p (%zu KB)", (void *)px, (void *)pw, img / 1024);

    memset(pw, 0, img);
    memcpy(pw, raw, opt->SizeOfHeaders < (uint32_t)fsz ? opt->SizeOfHeaders : (uint32_t)fsz);
    const sect_t *sec = (const sect_t *)(raw + pe_off + 4 + sizeof(coff_t) + coff->SizeOfOptionalHeader);
    for (int i = 0; i < coff->NumberOfSections; ++i)
    {
        if (sec[i].VirtualAddress + sec[i].SizeOfRawData > img)
            continue;
        if (sec[i].SizeOfRawData && sec[i].PointerToRawData + sec[i].SizeOfRawData <= (uint32_t)fsz)
            memcpy(pw + sec[i].VirtualAddress, raw + sec[i].PointerToRawData, sec[i].SizeOfRawData);
        L("   sezione %-8.8s rva %#06x  %u byte", sec[i].Name, sec[i].VirtualAddress, sec[i].SizeOfRawData);
    }

    /* rilocazioni */
    const int64_t delta = (int64_t)(uintptr_t)px - (int64_t)opt->ImageBase;
    const dir_t rel = opt->Directory[5];
    int nrel = 0;
    if (rel.VirtualAddress && rel.Size && delta)
    {
        uint32_t off = 0;
        while (off + 8 <= rel.Size)
        {
            const uint32_t page = *(uint32_t *)(pw + rel.VirtualAddress + off);
            const uint32_t blk = *(uint32_t *)(pw + rel.VirtualAddress + off + 4);
            if (blk < 8 || off + blk > rel.Size)
                break;
            const uint16_t *e = (const uint16_t *)(pw + rel.VirtualAddress + off + 8);
            for (uint32_t k = 0; k < (blk - 8) / 2; ++k)
            {
                const int type = e[k] >> 12, where = page + (e[k] & 0xFFF);
                if (type == 10 && where + 8 <= img) /* DIR64: l'indirizzo puo' non essere allineato */
                {
                    uint64_t v;
                    memcpy(&v, pw + where, 8);
                    v += (uint64_t)delta;
                    memcpy(pw + where, &v, 8);
                    ++nrel;
                }
            }
            off += blk;
        }
    }
    L("   rilocazioni applicate: %d (scostamento %+lld)", nrel, (long long)delta);

    /* importazioni */
    const dir_t imp = opt->Directory[1];
    int nimp = 0, nmiss = 0;
    if (imp.VirtualAddress && imp.Size)
    {
        const impdesc_t *d = (const impdesc_t *)(pw + imp.VirtualAddress);
        for (; d->Name; ++d)
        {
            const char *dll = (const char *)(pw + d->Name);
            uint64_t *iat = (uint64_t *)(pw + d->FirstThunk);
            const uint64_t *ilt = (const uint64_t *)(pw + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
            for (int k = 0; ilt[k]; ++k)
            {
                const char *fname = (ilt[k] & (1ull << 63)) ? "(per ordinale)" : (const char *)(pw + (uint32_t)ilt[k] + 2);
                void *fn = 0;
                for (unsigned h = 0; h < sizeof(g_host) / sizeof(g_host[0]); ++h)
                    if (strcmp(g_host[h].name, fname) == 0)
                        fn = g_host[h].fn;
                iat[k] = (uint64_t)(uintptr_t)fn;
                L("   importa %s!%s -> %s", dll, fname, fn ? "risolta" : "NON DISPONIBILE");
                fn ? ++nimp : ++nmiss;
            }
        }
    }
    if (nmiss)
    {
        L("   %d importazioni non risolte: non eseguo", nmiss);
        free(raw);
        return -1;
    }

    /* verifica che il codice sia visibile dalla mappatura eseguibile */
    const uint32_t ep = opt->AddressOfEntryPoint;
    if (ep + 16 > img || memcmp(px + ep, pw + ep, 8) != 0)
    {
        L("   il codice non e' visibile dalla mappatura eseguibile: non eseguo");
        free(raw);
        return -1;
    }
    __builtin___clear_cache((char *)px, (char *)px + img);
    L("   chiamo il punto d'ingresso a %p ...", (void *)(px + ep));
    const int rv = call_win_entry(px + ep);
    L("   RISULTATO: il programma Windows ha restituito 0x%04X", (unsigned)rv);
    free(raw);
    return rv;
}

int main(int argc, char **argv)
{
    mkdir("/data/ps_play", 0777);
    mkdir("/data/ps_play/logs", 0777);
    g_log = fopen("/data/ps_play/logs/winepe.log", "w");
    L("==== caricatore PE su PS5 (tappa 2) ====");
    if (argc > 1)
        load_and_run(argv[1]);
    else
    {
        const int a = load_and_run("/data/ps_play/wine/test1.exe");
        const int b = load_and_run("/data/ps_play/wine/test2.exe");
        L("==== esito: test1 %s (0x%04X), test2 %s (0x%04X) ====", a == 0x5AFE ? "OK" : "NON RIUSCITO",
          (unsigned)a, b == 0x1234 ? "OK" : "NON RIUSCITO", (unsigned)b);
        if (a == 0x5AFE && b == 0x1234)
            L("TAPPA 2 SUPERATA: la PS5 esegue programmi Windows (sezioni, rilocazioni, importazioni)");
    }
    if (g_log)
        fclose(g_log);
    return 0;
}
