# v7.26: tastiera di sistema della PS5 (sceImeDialog) al posto di quella del kit
# Tutta la tastiera passa da kbd_open(target) e il testo confermato da kbd_commit(): ora
# kbd_open apre la tastiera di sistema; a ogni frame se ne legge lo stato e, a conferma, il
# testo (UTF-16 -> UTF-8) segue lo stesso percorso di prima.
# Sicurezza (struttura dei parametri dalla PS4/OpenOrbis, SDK senza intestazioni):
#  - se sceImeDialogInit fallisce -> si apre subito la tastiera del kit (errore nel log)
#  - marcatore /data/ps_play/ime_open.txt scritto prima e cancellato dopo: se all'avvio c'e'
#    ancora, la tastiera di sistema aveva fatto chiudere l'app -> disattivata in automatico
#  - /data/ps_play/kbd_kit.txt forza la tastiera del kit
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

save('src/ppcore/pp_ime.c', r'''/* PS Play Native GL v7.25 - tastiera di sistema (sceImeDialog). */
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

int sceImeDialogInit(const PpImeParam *param, const void *extended);
int sceImeDialogGetStatus(void);
int sceImeDialogGetResult(PpImeResult *result);
int sceImeDialogTerm(void);
int sceUserServiceGetInitialUser(int32_t *user);

#define IME_MAX 256
static uint16_t s_buf[IME_MAX + 1];
static uint16_t s_title[96];
static int s_open;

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
    PpImeParam p;
    memset(&p, 0, sizeof p);
    int32_t uid = -1;
    if (sceUserServiceGetInitialUser(&uid) != 0)
        uid = 0xFE; /* utente di sistema */
    if (max_len <= 0 || max_len > IME_MAX)
        max_len = IME_MAX;
    utf8_to_16(initial, s_buf, IME_MAX + 1);
    utf8_to_16(title, s_title, sizeof s_title / sizeof s_title[0]);
    p.userId = uid;
    p.type = type;
    p.enterLabel = 0;
    p.maxTextLength = (uint32_t)max_len;
    p.inputTextBuffer = s_buf;
    p.posx = 960.0f;
    p.posy = 540.0f;
    p.horizontalAlignment = 1;
    p.verticalAlignment = 1;
    p.title = s_title;
    const int rc = sceImeDialogInit(&p, NULL);
    if (rc == 0)
        s_open = 1;
    return rc;
}

/* 0 aperta, 1 confermata (testo in out), 2 annullata, -1 non aperta */
int pp_ime_poll(char *out, size_t cap)
{
    if (!s_open)
        return -1;
    const int st = sceImeDialogGetStatus();
    if (st == 1)
        return 0;
    if (st != 2) { /* stato inatteso: si chiude */
        sceImeDialogTerm();
        s_open = 0;
        return 2;
    }
    PpImeResult r;
    memset(&r, 0, sizeof r);
    sceImeDialogGetResult(&r);
    sceImeDialogTerm();
    s_open = 0;
    if (r.endstatus != 0)
        return 2;
    utf16_to_8(s_buf, out, cap);
    return 1;
}
''')

s = load('src/concepts/psplay.cpp')
s = rep(s, '''extern "C" std::size_t pp_thread_default_stack(void); // v7.25 (src/runtime/thread_stack.c)''',
        '''extern "C" std::size_t pp_thread_default_stack(void); // v7.25 (src/runtime/thread_stack.c)
extern "C" int pp_ime_open(const char *title, const char *initial, int max_len, int type); // v7.25
extern "C" int pp_ime_poll(char *out, std::size_t cap);''')

s = rep(s, '''    void kbd_open(int target, app::Feedback &feedback)
    {
        kbd_open_ = true;
        kbd_target_ = target;
        kbd_text_.clear();
        kbd_row_ = kbd_col_ = 0;
        feedback.play(audio::Cue::modal_open, 0.85f);
    }''', '''    void kbd_open(int target, app::Feedback &feedback)
    {
        kbd_target_ = target;
        kbd_text_.clear();
        kbd_row_ = kbd_col_ = 0;
        // v7.25: tastiera di sistema della PS5 (ripiego: tastiera del kit)
        if (ime_enabled())
        {
            ime_wtxt(psplay::dp("/data/ps_play/ime_open.txt"), "1\\n");
            const int rc = pp_ime_open(T("PS Play", "PS Play"), "", 128, 0);
            if (rc == 0)
            {
                ime_active_ = true;
                feedback.play(audio::Cue::modal_open, 0.85f);
                return;
            }
            ::unlink(psplay::dp("/data/ps_play/ime_open.txt"));
            PPL_W("ime", "tastiera di sistema non disponibile (0x%08x): uso quella dell'app", static_cast<unsigned>(rc));
            ime_failed_ = true;
        }
        kbd_open_ = true;
        feedback.play(audio::Cue::modal_open, 0.85f);
    }
    static void ime_wtxt(const char *path, const char *txt)
    {
        if (FILE *f = std::fopen(path, "wb"))
        {
            std::fputs(txt, f);
            std::fclose(f);
        }
    }
    bool ime_enabled()
    {
        if (ime_checked_ < 0)
        {
            struct stat st {};
            ime_checked_ = 1;
            if (::stat(psplay::dp("/data/ps_play/kbd_kit.txt"), &st) == 0)
            {
                ime_checked_ = 0;
                PPL_I("ime", "kbd_kit.txt presente: tastiera dell'app");
            }
            else if (::stat(psplay::dp("/data/ps_play/ime_open.txt"), &st) == 0)
            {
                // l'ultima apertura non si e' chiusa: l'app si era fermata con la tastiera aperta
                ime_checked_ = 0;
                ime_wtxt(psplay::dp("/data/ps_play/kbd_kit.txt"), "auto\\n");
                ::unlink(psplay::dp("/data/ps_play/ime_open.txt"));
                PPL_E("ime", "la tastiera di sistema aveva fatto chiudere l'app: disattivata (cancella kbd_kit.txt per riprovare)");
            }
        }
        return ime_checked_ == 1 && !ime_failed_;
    }
    // v7.25: stato della tastiera di sistema, a ogni frame
    void ime_tick(app::Feedback &feedback)
    {
        if (!ime_active_)
            return;
        char buf[1024];
        const int r = pp_ime_poll(buf, sizeof(buf));
        if (r == 0)
            return;
        ime_active_ = false;
        ::unlink(psplay::dp("/data/ps_play/ime_open.txt"));
        if (r == 1)
        {
            kbd_text_ = buf;
            PPL_I("ime", "testo dalla tastiera di sistema (%zu byte)", kbd_text_.size());
            kbd_commit(feedback);
        }
        else
            feedback.play(audio::Cue::modal_close, 0.8f);
    }''')

# dispatcher: con la tastiera di sistema aperta l'app non reagisce al controller
s = rep(s, '''        if (notif_open_) // v7.25: il pannello notifiche prende il controller
            notif_update(input, feedback);''', '''        ime_tick(feedback); // v7.25: tastiera di sistema
        if (ime_active_)
            ; // la tastiera di sistema ha il controller
        else if (notif_open_) // v7.25: il pannello notifiche prende il controller
            notif_update(input, feedback);''')
s = rep(s, '''    int kbd_target_ = 0; // 0=shop, 1=stremio, 2=torrent''', '''    int kbd_target_ = 0; // 0=shop, 1=stremio, 2=torrent
    bool ime_active_ = false; // v7.25: tastiera di sistema aperta
    bool ime_failed_ = false;
    int ime_checked_ = -1;''')
save('src/concepts/psplay.cpp', s)
print('patch_v726_h_ime: ok')
