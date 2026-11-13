#ifndef PP_SYSBROWSER_H
#define PP_SYSBROWSER_H
#include <stdio.h>
#include <string.h>
static int pp_write_sysbrowser_url(const char *url){FILE *f=fopen("/data/ps_play/.sysbrowser_url","wb");if(!f)return -1;fwrite(url,1,strlen(url),f);fclose(f);return 0;}
/* v101.101: pp_open_system_browser rimossa — zero chiamanti; la WebUI usa sceSystemServiceLaunchWebBrowser */
#endif
