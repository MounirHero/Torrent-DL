# v9.19 (b): streaming still choppy (user). Console log v9.17: HEVC 10-bit 1280x536 decoded with 2 frame threads ->
#  "240 shown, 150 dropped late" and "480 shown, 307 dropped late" (~38% of the frames). Not the driver (one stall in
#  the whole video). 2 threads came from v8.99, when 6 frame threads ran out of memory on 1080p (each frame thread keeps
#  a frame in flight). Up to 720p (pixel count) frames are small (1280x720 10-bit ~2.8 MB), so 4 frame threads; 1080p
#  and above stay as tested (2 / 1). Works for every codec (slice threads would need WPP/tiles in the stream).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '''                const int vthreads = static_cast<long long>(cp->width) * cp->height <= 1920LL * 1088 ? 2 : 1;''',
           '''                const long long px = static_cast<long long>(cp->width) * cp->height;
                const int vthreads = px <= 1280LL * 720 ? 4 : px <= 1920LL * 1088 ? 2 : 1; // v9.19: 4 up to 720p (38% dropped with 2)''')
save('src/psplay/video_engine_ps5.hpp', v)
print('patch_v919_b_decode_threads: ok')
