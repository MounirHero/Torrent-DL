/* PS Play Native GL v7.25 - tastiera di sistema (sceImeDialog). */
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* SceImeDialogParam (layout PS4/PS5, 96 byte) */
typedef struct {
    int32_t userId;
    int32_t type;               /* 0 default, 1 latino base, 2 URL, 3 mail, 4 numeri */
    uint64_t supportedLanguages;
    int32_t enterLabel;         /* 0 default, 1 invia, 2 cerca, 3 vai */
    int32_t inputMethod;
    void *filter;
    uint32_t option;
    uint32_t maxTextLength;
    uint16_t *inputTextBuffer;
    float posx, posy;
    int32_t horizontalAlignment; /* 0 sx, 1 centro, 2 dx */
    int32_t verticalAlignment;   /* 0 alto, 1 centro, 2 basso */
    const uint16_t *placeholder;
    const uint16_t *title;
    int8_t reserved[16];
} PpImeParam;
_Static_assert(sizeof(PpImeParam) == 96, "SceImeDialogParam");

typedef struct {
    int32_t endstatus;           /* 0 OK, 1 annullato, 2 interrotto */
    int8_t reserved[12];
} PpImeResult;

int sceUserServiceGetInitialUser(int32_t *user);
int32_t sceKernelLoadStartModule(const char *name, size_t argc, const void *argv, uint32_t flags,
                                 void *opt, int *res);
int32_t sceKernelDlsym(int32_t handle, const char *symbol, void **addr);

/* v7.28: il modulo non e' caricato nel processo -> caricamento esplicito + dlsym */
static int (*p_init)(const PpImeParam *, const void *);
static int (*p_status)(void);
static int (*p_result)(PpImeResult *);
static int (*p_term)(void);
static int (*p_abort)(void); /* v10.02: close the dialog when the phone fills the field */
static int s_loaded; /* 0 = da provare, 1 = pronto, -1 = non disponibile */
static int s_load_err;

static int ime_load(void)
{
    if (s_loaded)
        return s_loaded;
    s_loaded = -1;
    {   /* dialoghi comuni: richiesti dalla tastiera su alcuni firmware */
        const int32_t hc = sceKernelLoadStartModule("/system/common/lib/libSceCommonDialog.sprx", 0, NULL, 0, NULL, NULL);
        if (hc >= 0) {
            int (*cd_init)(void) = NULL;
            sceKernelDlsym(hc, "sceCommonDialogInitialize", (void **)&cd_init);
            if (cd_init)
                cd_init(); /* "gia' inizializzato" va bene */
        }
    }
    const int32_t h = sceKernelLoadStartModule("/system/common/lib/libSceImeDialog.sprx", 0, NULL, 0, NULL, NULL);
    if (h < 0) {
        s_load_err = h;
        return s_loaded;
    }
    sceKernelDlsym(h, "sceImeDialogInit", (void **)&p_init);
    sceKernelDlsym(h, "sceImeDialogGetStatus", (void **)&p_status);
    sceKernelDlsym(h, "sceImeDialogGetResult", (void **)&p_result);
    sceKernelDlsym(h, "sceImeDialogTerm", (void **)&p_term);
    sceKernelDlsym(h, "sceImeDialogAbort", (void **)&p_abort); /* optional */
    if (!p_init || !p_status || !p_result || !p_term) {
        s_load_err = -2;
        return s_loaded;
    }
    s_loaded = 1;
    return s_loaded;
}
/* per i log: 0 ok, altrimenti il codice dell'ultimo errore di caricamento */
int pp_ime_load_error(void) { return s_load_err; }

#define IME_MAX 256
static uint16_t s_buf[IME_MAX + 1];
static uint16_t s_title[96];
static int s_open;
static int s_enter_label; /* v9.31: label of the keyboard's Enter key for the next open */
void pp_ime_set_enter_label(int label) { s_enter_label = (label >= 0 && label <= 3) ? label : 0; }
/* v10.02: options of the next open only - 0x04 = password (characters hidden), 0x02 = no auto capitals */
static uint32_t s_option = 0;
void pp_ime_set_option(uint32_t option) { s_option = option; }

static void utf8_to_16(const char *in, uint16_t *out, size_t cap)
{
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)(in ? in : "");
    while (*p && o + 1 < cap) {
        uint32_t c = *p++;
        if (c >= 0xF0 && p[0] && p[1] && p[2]) { c = ((c & 7) << 18) | ((p[0] & 63) << 12) | ((p[1] & 63) << 6) | (p[2] & 63); p += 3; }
        else if (c >= 0xE0 && p[0] && p[1]) { c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
        else if (c >= 0xC0 && p[0]) { c = ((c & 31) << 6) | (p[0] & 63); p += 1; }
        if (c >= 0x10000) {
            if (o + 2 >= cap) break;
            c -= 0x10000;
            out[o++] = (uint16_t)(0xD800 + (c >> 10));
            out[o++] = (uint16_t)(0xDC00 + (c & 0x3FF));
        } else
            out[o++] = (uint16_t)c;
    }
    out[o] = 0;
}

static void utf16_to_8(const uint16_t *in, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 4 < cap; i++) {
        uint32_t c = in[i];
        if (c >= 0xD800 && c < 0xDC00 && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (in[i + 1] - 0xDC00);
            i++;
        }
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) { out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
        else { out[o++] = (char)(0xF0 | (c >> 18)); out[o++] = (char)(0x80 | ((c >> 12) & 63)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
    }
    out[o] = 0;
}

/* apre la tastiera; 0 ok, altrimenti il codice d'errore di sistema */
int pp_ime_open(const char *title, const char *initial, int max_len, int type)
{
    if (s_open)
        return 0;
    if (ime_load() != 1)
        return s_load_err ? s_load_err : -3;
    PpImeParam p;
    memset(&p, 0, sizeof p);
    extern int pp_user_id(const char **source); /* v8.99: also in a relaunched PS Play */
    int32_t uid = pp_user_id(NULL);
    if (uid == -1)
        uid = 0xFE; /* utente di sistema */
    if (max_len <= 0 || max_len > IME_MAX)
        max_len = IME_MAX;
    utf8_to_16(initial, s_buf, IME_MAX + 1);
    utf8_to_16(title, s_title, sizeof s_title / sizeof s_title[0]);
    p.userId = uid;
    p.type = type;
    p.enterLabel = s_enter_label;
    s_enter_label = 0;
    const uint32_t option = s_option; /* v10.02 */
    s_option = 0;
    p.option = option;
    p.maxTextLength = (uint32_t)max_len;
    p.inputTextBuffer = s_buf;
    p.posx = 960.0f;
    p.posy = 540.0f;
    p.horizontalAlignment = 1;
    p.verticalAlignment = 1;
    p.title = s_title;
    int rc = p_init(&p, NULL);
    if (rc != 0 && option != 0) { /* v10.02: a rejected option (password flag) must not drop to the app keyboard */
        p.option = 0;
        rc = p_init(&p, NULL);
    }
    if (rc != 0 && max_len > 256) { /* some firmwares reject a long max length */
        p.maxTextLength = 256;
        rc = p_init(&p, NULL);
    }
    if (rc == 0)
        s_open = 1;
    return rc;
}

/* 0 aperta, 1 confermata (testo in out), 2 annullata, -1 non aperta */
int pp_ime_poll(char *out, size_t cap)
{
    if (!s_open)
        return -1;
    const int st = p_status();
    if (st == 1)
        return 0;
    if (st != 2) { /* stato inatteso: si chiude */
        p_term();
        s_open = 0;
        return 2;
    }
    PpImeResult r;
    memset(&r, 0, sizeof r);
    p_result(&r);
    p_term();
    s_open = 0;
    if (r.endstatus != 0)
        return 2;
    utf16_to_8(s_buf, out, cap);
    return 1;
}

/* v10.02: the text came from the phone / PC (web panel): close the system keyboard without its result */
void pp_ime_abort(void)
{
    if (!s_open) return;
    if (p_abort) p_abort();
    if (p_term) p_term();
    s_open = 0;
}
