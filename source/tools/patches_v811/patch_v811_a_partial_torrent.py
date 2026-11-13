# v8.11 (a): watch a torrent while it is still downloading
# The v8.09 read-ahead read missing pieces as zeros (the file is preallocated), so playing past
# the downloaded part corrupted the picture. Now the read-ahead asks the torrent engine whether
# the next chunk is complete before reading it, and waits (polling every 250 ms) when it is not.
#  - engine: pp_bt_dl_range_ready(slot, offset, length) -> 1 when every piece of that range of
#    the streamed file is complete. Non-blocking: if the engine is busy it answers "not yet".
#  - service (ppdl v3): new TREADY command, so it also works with background torrents.
#  - app: BtRemote::range_ready routes to the service or to the local engine; the read-ahead gets
#    a hook that maps the file path to its torrent slot (looked up once per file).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# --- engine ---
b = load('src/vendor/ppbt/pp_bt_download.c')
b += r'''
/* v8.11: is [off, off+len) of the streamed file fully downloaded? Never blocks: if the engine
 * lock is busy it answers "not yet" and the caller retries. */
int pp_bt_dl_range_ready(int slot, long long off, long long len)
{
    if (slot < 0 || slot >= BT4_SLOTS || off < 0 || len <= 0) return 0;
    if (pthread_mutex_trylock(&g_mtx) != 0) return 0;
    int ok = 0;
    bt4_slot *s = &g_slots[slot];
    tr_torrent *tor = s->tor;
    if (tor && tr_torrentHasMetadata(tor))
    {
        const tr_info *inf = tr_torrentInfo(tor);
        if (inf && inf->pieceSize > 0 && inf->fileCount > 0)
        {
            int fi = bt4_pick_file(s);
            if (fi < 0 || fi >= (int)inf->fileCount) fi = 0;
            const tr_file *f = &inf->files[fi];
            if ((uint64_t)off >= f->length) ok = 1; /* past the end: nothing to wait for */
            else
            {
                uint64_t a = f->offset + (uint64_t)off;
                uint64_t e = a + (uint64_t)len;
                if (e > f->offset + f->length) e = f->offset + f->length;
                ok = 1;
                for (uint64_t p = a / inf->pieceSize; p <= (e - 1) / inf->pieceSize; ++p)
                    if (!tr_torrentPieceIsComplete(tor, (tr_piece_index_t)p)) { ok = 0; break; }
            }
        }
    }
    pthread_mutex_unlock(&g_mtx);
    return ok;
}
'''
save('src/vendor/ppbt/pp_bt_download.c', b)
for hp in ('src/vendor/ppbt/pp_bt_download.h', 'src/ppcore/pp_bt_download.h'):
    hh = load(hp)
    hh = rep(hh, 'void pp_bt_dl_seed_pause(int on); /* v8.06: upload fermo mentre si guarda */',
             'void pp_bt_dl_seed_pause(int on); /* v8.06: upload fermo mentre si guarda */\n'
             'int pp_bt_dl_range_ready(int slot, long long off, long long len); /* v8.11 */')
    save(hp, hh)

# --- service ---
m = load('tools/ppdl/ppdl_main.c')
m = rep(m, '''    else if (strncmp(line, "TSEED ", 6) == 0)''', '''    else if (strncmp(line, "TREADY ", 7) == 0) /* v8.11: is this range downloaded? */
    {
        int a = 0; long long o = 0, l = 0;
        sscanf(line + 7, "%d %lld %lld", &a, &o, &l);
        reply(fd, pp_bt_dl_range_ready(a, o, l) ? "1\\n" : "0\\n");
    }
    else if (strncmp(line, "TSEED ", 6) == 0)''')
save('tools/ppdl/ppdl_main.c', m)
shutil.copyfile(os.path.join(HERE, 'files', 'ppdl.elf'), os.path.join(ROOT, 'tools/ppdl/ppdl.elf'))

# --- app routing ---
r = load('src/psplay/bt_remote.hpp')
r = rep(r, '''    void seed_pause(int on)
    {''', '''    bool range_ready(int slot, long long off, long long len) // v8.11
    {
        if (!remote())
            return pp_bt_dl_range_ready(slot, off, len) != 0;
        std::string out;
        if (!BgDl::get().ask_public("TREADY " + std::to_string(slot) + " " + std::to_string(off) + " " +
                                    std::to_string(len), out))
            return true; // service unreachable: do not stall the player
        return !out.empty() && out[0] == '1';
    }
    void seed_pause(int on)
    {''')
save('src/psplay/bt_remote.hpp', r)

# --- read-ahead waits for missing pieces ---
ra = load('src/psplay/readahead.hpp')
ra = rep(ra, '#include <cstring>\n', '#include <cstring>\n#include <functional>\n')
ra = rep(ra, 'namespace psplay\n{\nclass ReadAhead', '''namespace psplay
{
// v8.11: answers "is [off, off+len) of this file already downloaded?" (set by the app; unset = yes)
inline std::function<bool(const std::string &, std::int64_t, std::size_t)> g_range_ready;

class ReadAhead''')
ra = rep(ra, '''    bool open(const std::string &path)
    {''', '''    bool open(const std::string &path)
    {
        path_ = path;''')
ra = rep(ra, '''            const ssize_t r = ::pread(fd_, chunk.data(), kChunk, at);''',
        '''            // v8.11: a torrent still downloading: wait until this chunk exists on disk
            if (g_range_ready && !g_range_ready(path_, at, kChunk))
            {
                std::unique_lock<std::mutex> lk(mx_);
                waiting_ = true;
                cv_.wait_for(lk, std::chrono::milliseconds(250), [&] { return stop_ || gen != gen_; });
                continue;
            }
            waiting_ = false;
            const ssize_t r = ::pread(fd_, chunk.data(), kChunk, at);''')
ra = rep(ra, '''    int fd_ = -1;''', '''  public:
    bool waiting() const { return waiting_; } // v8.11: buffering for missing pieces

  private:
    std::string path_;
    std::atomic<bool> waiting_{false};
    int fd_ = -1;''')
ra = rep(ra, '#include <condition_variable>\n', '#include <atomic>\n#include <chrono>\n#include <condition_variable>\n')
save('src/psplay/readahead.hpp', ra)

# --- app installs the hook once ---
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void tor_stream_tick()
    {''', '''    static bool tor_range_ready(const std::string &path, std::int64_t off, std::size_t len) // v8.11
    {
        static std::mutex mx;
        static std::string last_path;
        static int last_slot = -2;
        int slot;
        {
            std::lock_guard<std::mutex> lk(mx);
            if (path != last_path)
            {
                last_path = path;
                last_slot = -1;
                for (int sl = 0; sl < 3; ++sl)
                    if (const char *p = psplay::bt_slot_stream_path(sl))
                        if (path == p) { last_slot = sl; break; }
            }
            slot = last_slot;
        }
        if (slot < 0)
            return true; // not a torrent we manage: read normally
        return psplay::BtRemote::get().range_ready(slot, off, static_cast<long long>(len));
    }
    void tor_stream_tick()
    {''')
s = rep(s, '''        probe_tick();      // v8.04: esiti del controllo dei link''',
        '''        probe_tick();      // v8.04: esiti del controllo dei link
        if (!psplay::g_range_ready) // v8.11: the read-ahead waits for missing torrent pieces
            psplay::g_range_ready = &PsPlay::tor_range_ready;''')
save('src/concepts/psplay.cpp', s)
print('patch_v811_a_partial_torrent: ok')
