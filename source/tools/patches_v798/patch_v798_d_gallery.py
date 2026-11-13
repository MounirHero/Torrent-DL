# v7.98 (d): gallery image viewer non mostrava le foto
# photo_texture() usava png_decode diretto (limite 4096 px dalla v7.96) e gestiva solo
# jpg/png; le foto grandi da telefono (>4096) o webp/gif/bmp non comparivano. Ora usa
# image_decode (che passa da FFmpeg per i formati e le dimensioni non coperte dal decoder
# PNG), con gli stessi formati del disegno.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (!has_ext(media_path_.c_str(), {"jpg", "jpeg", "png"}))
            return 0;
        psplay::crumb(std::string("photo:") + media_path_);
        // decode -> rotate CPU -> upload
        std::vector<std::uint8_t> rgba;
        int w = 0, h = 0;
        if (!psplay::png_decode(media_path_, rgba, w, h))
        {
            // jpeg: usa load_texture? nanojpeg non espone il buffer: decodifica minima
            // riusiamo il decoder via file temporaneo: fallback nessuna rotazione
            const std::uint32_t t = psplay::load_texture(media_path_);
            if (t)
                photo_tex_cache_[key] = t;
            return t;
        }''',
        '''        if (!has_ext(media_path_.c_str(), {"jpg", "jpeg", "png", "webp", "gif", "bmp"}))
            return 0;
        psplay::crumb(std::string("photo:") + media_path_);
        // v7.98: image_decode copre jpg/png/webp e le foto grandi (via FFmpeg); con rotazione
        // il PNG passa dal decoder nativo, altrimenti si usa image_decode.
        std::vector<std::uint8_t> rgba;
        int w = 0, h = 0;
        const bool want_rot = (photo_rot_ & 3) != 0;
        bool ok = false;
        if (want_rot && has_ext(media_path_.c_str(), {"png"}))
            ok = psplay::png_decode(media_path_, rgba, w, h);
        if (!ok)
            ok = psplay::image_decode(media_path_, rgba, w, h);
        if (!ok || w <= 0 || h <= 0)
            return 0;''')
save('src/concepts/psplay.cpp', s)
print('patch_v798_d_gallery: ok')
