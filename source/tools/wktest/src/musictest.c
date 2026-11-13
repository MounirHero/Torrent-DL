/* PS Play — musictest.elf : probe the PS5 "Custom Music" system API (libSceCustomMusicCore). This is how apps like
 * Spotify play audio that keeps going OUTSIDE the app, registered as a system background-music source. If these symbols
 * resolve and init succeeds, PS Play can register as a media/music app and play audio system-wide.
 * Run -> read /data/ps_play/musictest.log. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>

extern int sceKernelLoadStartModule(const char*,size_t,const void*,unsigned,void*,void*);
extern int sceKernelDlsym(int,const char*,void**);

static FILE *g_log;
static void L(const char *f,...){va_list a;va_start(a,f);char b[1024];vsnprintf(b,sizeof b,f,a);va_end(a);if(g_log){fputs(b,g_log);fputc('\n',g_log);fflush(g_log);}}

int main(void){
    g_log=fopen("/data/ps_play/musictest.log","w");
    L("PS Play musictest - Custom Music (system background audio, like Spotify) probe");

    /* v2: the previous log stopped at the first load -> libSceSystemService crashed the process (its deps abort under
     * elfldr, same as libdump). Skip it. Load each module AFTER logging its name, so if one still crashes we see which. */
    static const char *const deps[]={
        "/system/common/lib/libSceCustomMusicCore.sprx",
        "/system/common/lib/libSceCustomMusicAudioOut.sprx",
        "/system/common/lib/libSceMusicCoreInterface.sprx",
        "/system/common/lib/libSceCustomMusicSysCallWrapper.sprx", NULL };
    int cm=-1, mci=-1;
    for(int i=0;deps[i];i++){
        L("about to load %s ...", deps[i]);
        int h=sceKernelLoadStartModule(deps[i],0,0,0,0,0);
        L("  -> 0x%x %s",h,h<0?"(FAILED)":"");
        if(strstr(deps[i],"CustomMusicCore")) cm=h;
        if(strstr(deps[i],"MusicCoreInterface")) mci=h;
    }

    /* candidate Custom Music / Music Core API names (from Sony SDK conventions) */
    static const char *const syms[]={
        "sceCustomMusicCoreInitialize","sceCustomMusicCoreStart","sceCustomMusicCoreOpen",
        "sceCustomMusicCoreRegister","sceCustomMusicAudioOutInitialize","sceCustomMusicAudioOutOpen",
        "sceCustomMusicAudioOutOutput","sceMusicCoreInterfaceInitialize","sceMusicCoreInterfacePlay",
        "sceMusicPlayerServiceInitialize","sceCustomMusicCoreSetState","sceCustomMusicCoreGetState",
        "sceCustomMusicCorePlay","sceCustomMusicCoreSetContentList","sceCustomMusicCoreNotify", NULL };
    for(int h=0; h<2; h++){
        int mod = h==0?cm:mci;
        if(mod<0) continue;
        L("\n--- symbols in %s ---", h==0?"CustomMusicCore":"MusicCoreInterface");
        for(int i=0;syms[i];i++){ void*a=NULL; int rc=sceKernelDlsym(mod,syms[i],&a);
            if(rc==0&&a) L("  %-42s = %p",syms[i],a); }
    }
    L("\n==== DONE ==== if CustomMusicCore loaded and symbols resolved, PS Play can be a system music app.");
    if(g_log) fclose(g_log);
    return 0;
}
