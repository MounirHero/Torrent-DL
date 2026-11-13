# v8.05 (e): streaming da torrent piu' fluido
# Il download era sequenziale "dall'inizio" e basta: l'indice del file (moov negli MP4, cues negli
# MKV, spesso in fondo) arrivava per ultimo e, dopo un salto, il motore continuava a scaricare
# dall'inizio invece che dal punto in riproduzione.
# Ora in modalita' streaming l'ordine dei pezzi e':
#   1. la coda del file in streaming (ultimi ~1%, almeno 2 pezzi) -> indice subito disponibile
#   2. i pezzi dal punto di riproduzione in avanti, in ordine
#   3. il resto, in ordine
# Il player comunica la posizione di lettura ogni mezzo secondo (comando nella coda del motore,
# nessun lock preso dal thread dell'interfaccia).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
T = 'src/vendor/transmission/libtransmission/'
h = load(T + 'torrent.h')
h = rep(h, '    bool sequentialDownload;', '''    bool sequentialDownload;
    /* PSPLAY v8.05: finestra di streaming (pezzi del file in riproduzione) */
    int streamFirstPiece, streamLastPiece, streamPlayPiece;''')
save(T + 'torrent.h', h)

p = load(T + 'peer-mgr.c')
p = rep(p, '''    if (tor->sequentialDownload)
    {
        if (a->index < b->index)
        {
            return -1;
        }

        if (a->index > b->index)
        {
            return 1;
        }

        return 0;
    }''', '''    if (tor->sequentialDownload)
    {
        /* PSPLAY v8.05: coda del file (indice MP4/MKV) -> dal punto di riproduzione in avanti
           -> il resto; a parita' di gruppo, in ordine di indice */
        int last = tor->streamLastPiece > 0 ? tor->streamLastPiece : (int)tor->info.pieceCount - 1;
        int span = last - tor->streamFirstPiece + 1;
        int tail = span / 100;
        if (tail < 2) tail = 2;
        int tail_from = last - tail + 1;
        int play = tor->streamPlayPiece > tor->streamFirstPiece ? tor->streamPlayPiece : tor->streamFirstPiece;
        int ga = ((int)a->index >= tail_from && (int)a->index <= last) ? 0 : ((int)a->index >= play ? 1 : 2);
        int gb = ((int)b->index >= tail_from && (int)b->index <= last) ? 0 : ((int)b->index >= play ? 1 : 2);
        if (ga != gb)
        {
            return ga < gb ? -1 : 1;
        }

        if (a->index < b->index)
        {
            return -1;
        }

        if (a->index > b->index)
        {
            return 1;
        }

        return 0;
    }''')
save(T + 'peer-mgr.c', p)

b = load('src/vendor/ppbt/pp_bt_download.c')
b = rep(b, 'enum { BT4C_PAUSE_SLOT = 1, BT4C_STOP_SLOT, BT4C_PAUSE_ALL, BT4C_STOP_ALL, BT4C_SELECT };',
        'enum { BT4C_PAUSE_SLOT = 1, BT4C_STOP_SLOT, BT4C_PAUSE_ALL, BT4C_STOP_ALL, BT4C_SELECT, BT4C_STREAM_POS };\n'
        'static void bt4_impl_stream_pos(int slot, int mb);')
b = rep(b, '            case BT4C_SELECT: bt4_impl_select_file(cmds[i].a); break;',
        '            case BT4C_SELECT: bt4_impl_select_file(cmds[i].a); break;\n'
        '            case BT4C_STREAM_POS: bt4_impl_stream_pos(cmds[i].a, cmds[i].b); break;')
b += r'''

/* ---- v8.05: finestra di streaming ------------------------------------------------ */
/* eseguito nel ciclo dei comandi (sessione gia' bloccata) */
static void bt4_impl_stream_pos(int slot, int mb)
{
    if (slot < 0 || slot >= BT4_SLOTS) return;
    bt4_slot *s = &g_slots[slot];
    tr_torrent *tor = s->tor;
    if (!tor || !tr_torrentHasMetadata(tor)) return;
    const tr_info *inf = tr_torrentInfo(tor);
    if (!inf || inf->pieceSize == 0 || inf->fileCount == 0) return;
    int fi = bt4_pick_file(s);
    if (fi < 0 || fi >= (int)inf->fileCount) fi = 0;
    const tr_file *f = &inf->files[fi];
    uint64_t abs = f->offset + (uint64_t)(mb < 0 ? 0 : mb) * 1048576ULL;
    if (abs >= f->offset + f->length && f->length > 0) abs = f->offset + f->length - 1;
    int first = (int)(f->offset / inf->pieceSize);
    int lastp = (int)((f->offset + (f->length ? f->length - 1 : 0)) / inf->pieceSize);
    int play = (int)(abs / inf->pieceSize);
    if (tor->streamFirstPiece == first && tor->streamLastPiece == lastp &&
        play >= tor->streamPlayPiece && play - tor->streamPlayPiece < 4)
        return; /* nessun cambio rilevante: non riordinare */
    tor->streamFirstPiece = first;
    tor->streamLastPiece = lastp;
    tor->streamPlayPiece = play;
    tr_torrentSetSequentialDownload(tor, true);
    tr_peerMgrRebuildRequests(tor);
}

void pp_bt_dl_set_stream_pos(int slot, long long byte_pos)
{
    if (slot < 0 || slot >= BT4_SLOTS || byte_pos < 0) return;
    bt4_push(BT4C_STREAM_POS, slot, (int)(byte_pos / 1048576LL));
}
'''
b = b.replace('#include "transmission.h"\n', '#include "transmission.h"\n#include "peer-mgr.h"  /* v8.05: riordino dei pezzi */\n', 1)
save('src/vendor/ppbt/pp_bt_download.c', b)
for hp in ('src/vendor/ppbt/pp_bt_download.h', 'src/ppcore/pp_bt_download.h'):
    hh = load(hp)
    hh = rep(hh, 'const char *pp_bt_dl_slot_stream_path(int slot);',
             'const char *pp_bt_dl_slot_stream_path(int slot);\n'
             'void pp_bt_dl_set_stream_pos(int slot, long long byte_pos); /* v8.05: posizione del player */')
    save(hp, hh)

v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '    AVFormatContext *fmt_ = nullptr;', '''    AVFormatContext *fmt_ = nullptr;

  public:
    // v8.05: posizione di lettura approssimata del demuxer (per lo streaming da torrent)
    long long read_pos() const
    {
        const AVFormatContext *f = fmt_;
        return (f && f->pb) ? static_cast<long long>(f->pb->pos) : -1;
    }

  private:''')
save('src/psplay/video_engine_ps5.hpp', v)

s = load('src/concepts/psplay.cpp')
s = rep(s, '        probe_tick();      // v8.04: esiti del controllo dei link',
        '''        probe_tick();      // v8.04: esiti del controllo dei link
        tor_stream_tick(); // v8.05: posizione del player al motore torrent''')
s = rep(s, '    // v8.04: esiti dei probe + browser automatico quando il risolutore lo chiede (ogni frame)',
        '''    // v8.05: se il video in riproduzione e' lo stream di un torrent, comunica la posizione
    std::string tor_stream_path_;
    int tor_stream_slot_ = -1;
    double tor_stream_t_ = 0;
    void tor_stream_tick()
    {
        if (page_ != Page::video || !playing_ || clock_ - tor_stream_t_ < 0.5) return;
        tor_stream_t_ = clock_;
        if (media_path_ != tor_stream_path_) // slot cercato una volta per file (niente lock a ogni giro)
        {
            tor_stream_path_ = media_path_;
            tor_stream_slot_ = -1;
            if (media_path_.find("/torrents/") != std::string::npos)
                for (int sl = 0; sl < 3; ++sl)
                    if (const char *p = pp_bt_dl_slot_stream_path(sl))
                        if (media_path_ == p) { tor_stream_slot_ = sl; break; }
        }
        if (tor_stream_slot_ >= 0)
        {
            const long long pos = video_.read_pos();
            if (pos >= 0) pp_bt_dl_set_stream_pos(tor_stream_slot_, pos);
        }
    }
    // v8.04: esiti dei probe + browser automatico quando il risolutore lo chiede (ogni frame)''')
save('src/concepts/psplay.cpp', s)
print('patch_v805_e_tor_stream: ok')
