# v8.92 (d): the cover stored inside music files.
#  src/psplay/music_art.hpp (from files/): MP3 ID3v2.2/2.3/2.4 (APIC/PIC, latin-1 and UTF-16 descriptions), FLAC (PICTURE),
#  M4A/MP4 (moov > udta > meta > ilst > covr, moov also after mdat). The picture is written once per track to
#  /data/ps_play/cache/music_art (a ".none" marker remembers tracks without one). mu_cover_of() tries the track's own
#  picture first (cached per track: it is called while drawing), then cover.jpg / folder.jpg... as before.
#  Host test on crafted files (all six cases, picture bytes exact).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copy(os.path.join(HERE, 'files', 'music_art.hpp'), os.path.join(ROOT, 'src/psplay/music_art.hpp'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/pkginstall.hpp"', '#include "psplay/pkginstall.hpp"\n#include "psplay/music_art.hpp" // v8.92')
s = rep(s, '''    std::string mu_cover_of(const std::string &track) const
    {
        const std::string dir = track.substr(0, track.find_last_of('/'));''', '''    mutable std::string mu_art_track_, mu_art_file_; // v8.92: the track's own picture, cached per track
    std::string mu_cover_of(const std::string &track) const
    {
        if (track != mu_art_track_)
        {
            mu_art_track_ = track;
            mu_art_file_ = psplay::music_art::extract_cached(track, psplay::dp("/data/ps_play/cache/music_art"));
        }
        if (!mu_art_file_.empty()) return mu_art_file_; // v8.92: embedded cover first
        const std::string dir = track.substr(0, track.find_last_of('/'));''')
save('src/concepts/psplay.cpp', s)
print('patch_v892_d_music_art: ok')
