# v8.06 (f): stutter continuo guardando un torrent completo
# Il file di un torrent viene aperto come un file locale qualunque: FFmpeg legge a blocchi
# piccoli e, con il torrent che continua a scrivere/seedare sullo stesso disco, le letture
# arrivano in ritardo e il video singhiozza.
#  - buffer di lettura da 8 MB per i file locali (prima quello predefinito, 32 KB)
#  - su file di torrent: lettura in avanti piu' generosa e niente seek inutili
#  - a video aperto il torrent in riproduzione smette di inviare (upload a 0) e gli altri
#    torrent vanno in pausa: il disco e la rete restano al film
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '''        av_dict_set(&opts, "user_agent", "Mozilla/5.0 (PlayStation 5) PSPlay", 0);''',
        '''        av_dict_set(&opts, "user_agent", "Mozilla/5.0 (PlayStation 5) PSPlay", 0);
        // v8.06: buffer di lettura grande (file locali e torrent: letture rade e grosse)
        av_dict_set(&opts, "buffer_size", "8388608", 0);
        if (url_.rfind("http", 0) != 0)
            av_dict_set(&opts, "blocksize", "4194304", 0);''')
save('src/psplay/video_engine_ps5.hpp', v)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void tor_stream_tick()
    {
        if (page_ != Page::video || !playing_ || clock_ - tor_stream_t_ < 0.5) return;''',
        '''    int tor_focus_slot_ = -1; // v8.06: slot con priorita' mentre si guarda
    void tor_focus_set(int slot)
    {
        if (slot == tor_focus_slot_) return;
        for (int sl = 0; sl < 3; ++sl)
        {
            pp_bt_dl_status st{};
            if (pp_bt_dl_slot_status(sl, &st) != 0) continue;
            if (slot < 0)
                pp_bt_dl_slot_pause(sl, 0);              // si torna alla normalita'
            else if (sl != slot && st.status >= 1 && st.status <= 3)
                pp_bt_dl_slot_pause(sl, 1);              // gli altri aspettano
        }
        pp_bt_dl_seed_pause(slot >= 0 ? 1 : 0);          // niente upload mentre si guarda
        tor_focus_slot_ = slot;
        PPL_I("torrent", "slot in riproduzione: %d", slot);
    }
    void tor_stream_tick()
    {
        if (page_ != Page::video)
        {
            if (tor_focus_slot_ >= 0) tor_focus_set(-1); // uscito dal player: tutto come prima
            return;
        }
        if (!playing_ || clock_ - tor_stream_t_ < 0.5) return;''')
s = rep(s, '''        if (tor_stream_slot_ >= 0)
        {
            const long long pos = video_.read_pos();
            if (pos >= 0) pp_bt_dl_set_stream_pos(tor_stream_slot_, pos);
        }''', '''        if (tor_stream_slot_ >= 0)
        {
            tor_focus_set(tor_stream_slot_); // v8.06: disco e rete al film
            const long long pos = video_.read_pos();
            if (pos >= 0) pp_bt_dl_set_stream_pos(tor_stream_slot_, pos);
        }''')
save('src/concepts/psplay.cpp', s)

b = load('src/vendor/ppbt/pp_bt_download.c')
b = rep(b, 'enum { BT4C_PAUSE_SLOT = 1, BT4C_STOP_SLOT, BT4C_PAUSE_ALL, BT4C_STOP_ALL, BT4C_SELECT, BT4C_STREAM_POS };',
        'enum { BT4C_PAUSE_SLOT = 1, BT4C_STOP_SLOT, BT4C_PAUSE_ALL, BT4C_STOP_ALL, BT4C_SELECT, BT4C_STREAM_POS,\n'
        '       BT4C_SEED_PAUSE };')
b = rep(b, '            case BT4C_STREAM_POS: bt4_impl_stream_pos(cmds[i].a, cmds[i].b); break;',
        '            case BT4C_STREAM_POS: bt4_impl_stream_pos(cmds[i].a, cmds[i].b); break;\n'
        '            case BT4C_SEED_PAUSE: /* v8.06 */\n'
        '                if (g_session) {\n'
        '                    tr_sessionLimitSpeed(g_session, TR_UP, true);\n'
        '                    tr_sessionSetSpeedLimit_KBps(g_session, TR_UP, cmds[i].a ? 1u : (unsigned)BT4_UPLOAD_CAP);\n'
        '                }\n'
        '                break;')
b += '''
/* v8.06: ferma (quasi) l'upload mentre si guarda uno stream */
void pp_bt_dl_seed_pause(int on) { bt4_push(BT4C_SEED_PAUSE, on ? 1 : 0, 0); }
'''
save('src/vendor/ppbt/pp_bt_download.c', b)
for hp in ('src/vendor/ppbt/pp_bt_download.h', 'src/ppcore/pp_bt_download.h'):
    hh = load(hp)
    hh = rep(hh, 'void pp_bt_dl_set_stream_pos(int slot, long long byte_pos); /* v8.05: posizione del player */',
             'void pp_bt_dl_set_stream_pos(int slot, long long byte_pos); /* v8.05: posizione del player */\n'
             'void pp_bt_dl_seed_pause(int on); /* v8.06: upload fermo mentre si guarda */')
    save(hp, hh)
print('patch_v806_f_tor_play: ok')
