# v7.17: fondamenti (log console v7.16)
#  1. musica senza audio: gli MP3 con copertina hanno uno stream "video" PNG/JPEG
#     (attached picture). In sottofondo nessuno consuma i fotogrammi -> coda video piena,
#     demux fermo, nessun audio. Una copertina (AV_DISPOSITION_ATTACHED_PIC, o immagine
#     fissa PNG/JPEG/BMP) non e' piu' considerata video: il file e' riprodotto come audio.
#  2. galleria che si impallava: ogni miniatura era decodificata a piena risoluzione sul
#     thread dell'interfaccia (load_texture). Ora la CoverCache (2 thread, ridotte a 360 px).
#     Corretto anche il bug della CoverCache (v7.10): per i file locali decodificava il
#     percorso della cache su disco, che non esiste, invece del file.
#  3. shop vuoto: opendir("/app0/assets/catalogs") fallisce del tutto sulla console, quindi
#     anche la lettura di index.txt (v7.16) veniva saltata. Ora l'indice si legge comunque.
#  4. Stremio preconfigurato: Cinemeta + sorgenti HDHub (stesso indirizzo dell'ELF,
#     PP_STR_HDHUB_DEFAULT) + OpenSubtitles. Chi ha gia' addons.txt riceve HDHub una volta.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def rep_file(rel, pairs):
    p = os.path.join(ROOT, rel)
    s = io.open(p, encoding='utf-8').read()
    for old, new in pairs:
        assert s.count(old) == 1, (rel, old[:70], s.count(old))
        s = s.replace(old, new)
    io.open(p, 'w', encoding='utf-8').write(s)

rep_file('src/psplay/video_engine_ps5.hpp', [
('''        vs_ = av_find_best_stream(fmt_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);''',
 '''        vs_ = av_find_best_stream(fmt_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        // v7.17: la copertina di un file audio non e' video (senza consumatore dei
        // fotogrammi bloccava il demux e quindi l'audio)
        if (vs_ >= 0)
        {
            const AVStream *v = fmt_->streams[vs_];
            const AVCodecID c = v->codecpar->codec_id;
            const bool still = c == AV_CODEC_ID_PNG || c == AV_CODEC_ID_MJPEG || c == AV_CODEC_ID_BMP;
            if ((v->disposition & AV_DISPOSITION_ATTACHED_PIC) || (still && v->nb_frames <= 1))
            {
                PPL_I("video", "stream %d e' una copertina: riproduzione solo audio", vs_);
                vs_ = -1;
            }
        }'''),
])

rep_file('src/psplay/cover_cache.hpp', [
('''            const bool ok = fetch(url, path) && decode_small(path, rgba, w, h);''',
 '''            // v7.17: i file locali si decodificano direttamente (prima: percorso cache inesistente)
            const bool local = url.rfind("http", 0) != 0;
            const bool ok = fetch(url, path) && decode_small(local ? url : path, rgba, w, h);'''),
])

rep_file('src/concepts/psplay.cpp', [
# galleria: miniature asincrone
('''                    const std::uint32_t cover = psplay::load_texture(ph);
                    if (cover)''',
 '''                    // v7.17: miniatura asincrona (prima decodifica piena sul thread UI)
                    const std::uint32_t cover = psplay::CoverCache::get().texture(ph);
                    if (cover)'''),
# shop: indice anche se opendir fallisce
('''        if (DIR *ad = ::opendir("/app0/assets/catalogs"))
        {''',
 '''        // v7.17: sulla console opendir su /app0 puo' fallire del tutto: si va avanti con index.txt
        if (DIR *ad = ::opendir("/app0/assets/catalogs"); true)
        {'''),
('''            std::vector<std::string> names;
            while (dirent *de = ::readdir(ad))
                names.push_back(de->d_name);''',
 '''            std::vector<std::string> names;
            if (ad)
                while (dirent *de = ::readdir(ad))
                    names.push_back(de->d_name);'''),
# Stremio: HDHub predefinito
('''        if (urls.empty())
            urls = {"https://v3-cinemeta.strem.io/manifest.json",
                    "https://opensubtitles-v3.strem.io/manifest.json"};''',
 '''        // v7.17: preconfigurato come l'ELF: Cinemeta + sorgenti HDHub (+ sottotitoli)
        static const char *kHdhub = "https://hdhub.thevolecitor.qzz.io/manifest.json";
        if (urls.empty())
            urls = {"https://v3-cinemeta.strem.io/manifest.json", kHdhub,
                    "https://opensubtitles-v3.strem.io/manifest.json"};
        else if (std::none_of(urls.begin(), urls.end(),
                              [](const std::string &u) { return u.find("hdhub") != std::string::npos; }))
        {
            // chi ha gia' addons.txt lo riceve una sola volta (se poi lo rimuove, resta rimosso)
            const std::string mark = sx_dir() + "/.hdhub_default";
            struct stat st {};
            if (::stat(mark.c_str(), &st) != 0)
            {
                urls.insert(urls.begin() + 1, kHdhub);
                if (FILE *m = std::fopen(mark.c_str(), "wb"))
                    std::fclose(m);
                if (FILE *f = std::fopen((sx_dir() + "/addons.txt").c_str(), "wb"))
                {
                    for (const std::string &u : urls)
                        std::fprintf(f, "%s\\n", u.c_str());
                    std::fclose(f);
                }
                PPL_I("stremio", "aggiunte le sorgenti HDHub predefinite");
            }
        }'''),
])

# closedir protetto
p = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(p, encoding='utf-8').read()
old = '''            ::closedir(ad);
            if (manifest_dirty)'''
assert s.count(old) == 1
s = s.replace(old, '''            if (ad)
                ::closedir(ad);
            if (manifest_dirty)''')
assert s.count('psplay::log::init("PS Play Native GL v7.16");') == 1
s = s.replace('psplay::log::init("PS Play Native GL v7.16");', 'psplay::log::init("PS Play Native GL v7.17");')
io.open(p, 'w', encoding='utf-8').write(s)
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.016"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.016"', '"contentVersion": "01.007.017"'))
print('patch_v717_b_essentials: ok')
