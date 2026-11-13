/*
 * Strato di compatibilità PS5 per la parte Unix di Wine (PS Play).
 *
 * Il sistema della PS5 deriva da FreeBSD ma non espone tutto: qui stanno le poche funzioni che
 * mancano al collegamento di ntdll.
 *
 *  - amd64_{set,get}_gsbase / amd64_get_fsbase: Wine le usa per il TEB (il codice Windows legge
 *    gs:[0x30]). La PS5 non le esporta, ma esporta sysarch(), che è la chiamata sottostante;
 *    se manca anche quella si passa alla chiamata di sistema diretta (FreeBSD: numero 165).
 *    Verificato sulla console: GS impostato e riletto correttamente, anche per thread.
 *  - getfsent e compagne: elenco dei filesystem da /etc/fstab, che sulla PS5 non esiste.
 *  - _Unwind_Find_FDE: ricerca delle tabelle di unwinding, assente nella libreria di sistema.
 */

#if 0
#pragma makedep unix
#endif

#include "config.h"

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifdef HAVE_DLFCN_H
#include <dlfcn.h>
#endif

#define PS5_AMD64_GET_FSBASE 128
#define PS5_AMD64_SET_FSBASE 129
#define PS5_AMD64_GET_GSBASE 130
#define PS5_AMD64_SET_GSBASE 131

/* sysarch() come chiamata di sistema diretta (FreeBSD: 165) */
static int ps5_sysarch_syscall( int number, void *args )
{
    long rc;
    __asm__ volatile( "movq %1, %%rdi\n\t"
                      "movq %2, %%rsi\n\t"
                      "movl $165, %%eax\n\t"
                      "syscall\n\t"
                      "jnc 1f\n\t"
                      "negq %%rax\n\t"
                      "1:"
                      : "=a"(rc)
                      : "r"((long)number), "r"((long)(uintptr_t)args)
                      : "rdi", "rsi", "rcx", "r11", "memory" );
    if (rc < 0)
    {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

static int ps5_sysarch( int number, void *args )
{
    static int (*p_sysarch)( int, void * );
    static int resolved;

    if (!resolved)
    {
        resolved = 1;
#ifdef HAVE_DLFCN_H
        /* niente RTLD_DEFAULT (sospettato di bloccare il processo): libreria esplicita */
        void *hk = dlopen( "libkernel.sprx", RTLD_LAZY );
        if (hk) p_sysarch = dlsym( hk, "sysarch" );
#endif
        if (!p_sysarch) p_sysarch = ps5_sysarch_syscall;
    }
    return p_sysarch( number, args );
}

int amd64_set_gsbase( void *base )
{
    void *arg = base;
    return ps5_sysarch( PS5_AMD64_SET_GSBASE, &arg );
}

int amd64_get_gsbase( void **base )
{
    return ps5_sysarch( PS5_AMD64_GET_GSBASE, base );
}

int amd64_set_fsbase( void *base )
{
    void *arg = base;
    return ps5_sysarch( PS5_AMD64_SET_FSBASE, &arg );
}

int amd64_get_fsbase( void **base )
{
    return ps5_sysarch( PS5_AMD64_GET_FSBASE, base );
}

/* /etc/fstab non esiste sulla PS5: elenco vuoto */
struct fstab;
struct fstab *getfsent( void ) { return NULL; }
struct fstab *getfsspec( const char *spec ) { (void)spec; return NULL; }
struct fstab *getfsfile( const char *file ) { (void)file; return NULL; }
int setfsent( void ) { return 0; }
void endfsent( void ) { }

/* tabelle di unwinding non disponibili: nessuna trovata */
void *_Unwind_Find_FDE( void *pc, void *bases )
{
    (void)pc;
    (void)bases;
    return NULL;
}

/* Nomi interni della PS5: l'SDK dichiara dlopen e compagne con il prefisso "__", e mprotect
 * come kernel_mprotect. Qui si collegano ai nomi veri esportati dal sistema. */
#include <sys/mman.h>

extern void *dlopen( const char *, int );
extern void *dlsym( void *, const char * );
extern int dlclose( void * );
extern char *dlerror( void );

void *__dlopen( const char *path, int mode ) { return dlopen( path, mode ); }
void *__dlsym( void *handle, const char *name ) { return dlsym( handle, name ); }
int __dlclose( void *handle ) { return dlclose( handle ); }
char *__dlerror( void ) { return dlerror(); }
/* dladdr: Wine la usa per scoprire da dove e' stata caricata ntdll.so (init_paths).
 *
 * Prima versione (v7.50-7.56): chiamava sceKernelGetModuleInfoFromAddr con una struttura
 * di cui avevo INDOVINATO la dimensione. Quella vera e' piu' grande: il sistema scriveva oltre
 * il buffer e sovrascriveva il puntatore "info" sullo stack, che diventava 0; Wine andava in
 * crash scrivendoci sopra (verificato sulla console: SIGSEGV a 0x0 dentro __dladdr, istruzione
 * "mov %rcx,(%rax)").
 *
 * Ora niente strutture sconosciute: il percorso viene dalla variabile WINE_NTDLL_SO, impostata
 * dal payload di avvio, oppure dal percorso standard dell'installazione. Deterministico. */
typedef struct
{
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
} ps5_dl_info;

int __dladdr( const void *addr, void *vinfo )
{
    static char path[512];
    ps5_dl_info *info = vinfo;
    const char *env;

    (void)addr;
    if (!info) return 0;
    memset( info, 0, sizeof(*info) );
    env = getenv( "WINE_NTDLL_SO" );
    snprintf( path, sizeof(path), "%s", (env && env[0]) ? env : "/data/ps_play/wine/lib/ntdll.so" );
    info->dli_fname = path;
    return 1;
}
int kernel_mprotect( void *addr, size_t len, int prot ) { return mprotect( addr, len, prot ); }

/* ------------------------------------------------------------------
 * wineserver dentro il processo (PS5: niente secondi processi)
 *
 * Avvia wineserver_thread_main() su un thread e aspetta che il socket principale sia pronto,
 * così il client può connettersi subito dopo, esattamente come farebbe con il processo
 * separato. Il thread non ritorna: resta nel ciclo principale del server.
 * ------------------------------------------------------------------ */
#ifdef __PROSPERO__
#include <dlfcn.h>
#ifndef RTLD_LAZY
#define RTLD_LAZY 1
#endif
#include <pthread.h>
#include <string.h>
#include <time.h>

/* wineserver sta in una libreria a parte (niente conflitti di simboli dentro ntdll) e si
 * carica solo quando serve. Il nome del file deve essere un percorso assoluto: il caricatore
 * della PS5 risolve le dipendenze cosi'. */
typedef void (*wineserver_entry_t)( int debug );
static wineserver_entry_t ps5_wineserver_entry( void )
{
    static wineserver_entry_t entry;
    static int tried;
    if (!tried)
    {
        static const char * const paths[] = {
            "/data/ps_play/wine/lib/wineserver.so", "/data/wine/lib/wineserver.so", "wineserver.so" };
        unsigned i;
        tried = 1;
        for (i = 0; i < sizeof(paths)/sizeof(paths[0]) && !entry; i++)
        {
            void *h = dlopen( paths[i], RTLD_LAZY );
            if (h) entry = (wineserver_entry_t)dlsym( h, "wineserver_thread_main" );
        }
    }
    return entry;
}

static int ps5_server_debug;

static void *ps5_server_entry( void *arg )
{
    (void)arg;
    {
        wineserver_entry_t entry = ps5_wineserver_entry();
        if (entry) entry( ps5_server_debug );
    }
    return NULL;
}

int ps5_start_server_thread( int debug )
{
    pthread_attr_t attr;
    pthread_t tid;
    struct timespec ts = { 0, 20 * 1000 * 1000 };  /* 20 ms */
    int i;

    if (!ps5_wineserver_entry()) return -1;  /* libreria del server non trovata */
    ps5_server_debug = debug;
    pthread_attr_init( &attr );
    pthread_attr_setstacksize( &attr, 4 * 1024 * 1024 );
    pthread_attr_setdetachstate( &attr, PTHREAD_CREATE_DETACHED );
    if (pthread_create( &tid, &attr, ps5_server_entry, NULL )) return -1;
    pthread_attr_destroy( &attr );

    /* si lascia al server il tempo di creare il socket principale; se non e' ancora pronto
     * ci pensa il client, che riprova a connettersi da solo */
    for (i = 0; i < 10; i++) nanosleep( &ts, NULL );
    return 0;
}
#endif


/* ------------------------------------------------------------------
 * Traccia dei passi di avvio di Wine (/data/ps_play/logs/wine_trace.log)
 *
 * Ogni passo apre, scrive e chiude il file: niente buffer, cosi' anche se il processo muore
 * subito dopo, l'ultima riga scritta dice fin dove e' arrivato.
 * ------------------------------------------------------------------ */
#include <fcntl.h>
#include <unistd.h>
void ps5_trace( const char *step )
{
    char line[512];
    int fd, n;
    fd = open( "/data/ps_play/logs/wine_trace.log", O_WRONLY | O_CREAT | O_APPEND, 0666 );
    if (fd < 0) return;
    n = snprintf( line, sizeof(line), "[wine] %s\n", step ? step : "" );
    if (n > 0) write( fd, line, (size_t)n );
    close( fd );
}

#include <stdarg.h>
void ps5_tracef( const char *fmt, ... )
{
    char line[480];
    va_list a;
    va_start( a, fmt );
    vsnprintf( line, sizeof(line), fmt, a );
    va_end( a );
    ps5_trace( line );
}
