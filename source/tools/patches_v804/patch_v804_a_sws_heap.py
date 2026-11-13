# v8.04 (a): corruzione heap nella decodifica immagini FFmpeg (crash nello scroll della Shop)
# Molti crash (main, video, copertine, Shop) finivano allo stesso indirizzo di sistema
# rip=0x8000a4424: firma di heap corrotto. Contesto ricorrente: pic0.webp della Shop decodificati
# con FFmpeg. sws_scale scriveva in un vector "stretto" (larghezza*4 senza allineamento ne' margine):
# le routine SIMD di swscale scrivono a blocchi e possono superare la fine delle righe/del buffer.
# Ora la conversione scrive in un buffer allineato a 64 byte con righe arrotondate e margine,
# poi le righe vengono copiate nel buffer finale.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/psplay/image_ff.cpp')
s = rep(s, '''                        rgba.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u, 0);
                        std::uint8_t *dst[4] = {rgba.data(), nullptr, nullptr, nullptr};
                        int dst_ls[4] = {w * 4, 0, 0, 0};
                        ok = sws_scale(sws, frm->data, frm->linesize, 0, h, dst, dst_ls) == h;
                        sws_freeContext(sws);''',
        '''                        // v8.04: buffer allineato con righe arrotondate a 64 e margine (swscale SIMD
                        // scrive a blocchi oltre la fine delle righe): prima corrompeva l'heap
                        const int ls = ((w * 4) + 63) & ~63;
                        const std::size_t cap = static_cast<std::size_t>(ls) * static_cast<std::size_t>(h + 2) + 256;
                        std::uint8_t *tmp = static_cast<std::uint8_t *>(av_malloc(cap));
                        if (tmp)
                        {
                            std::uint8_t *dst[4] = {tmp, nullptr, nullptr, nullptr};
                            int dst_ls[4] = {ls, 0, 0, 0};
                            ok = sws_scale(sws, frm->data, frm->linesize, 0, h, dst, dst_ls) == h;
                            if (ok)
                            {
                                rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
                                for (int y = 0; y < h; ++y)
                                    std::memcpy(rgba.data() + static_cast<std::size_t>(y) * w * 4u,
                                                tmp + static_cast<std::size_t>(y) * ls, static_cast<std::size_t>(w) * 4u);
                            }
                            av_free(tmp);
                        }
                        sws_freeContext(sws);''')
if '#include <cstring>' not in s:
    s = s.replace('#include <string>', '#include <string>\n#include <cstring>', 1)
save('src/psplay/image_ff.cpp', s)
print('patch_v804_a_sws_heap: ok')
