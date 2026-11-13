# v7.81 (a): CRASH nei thread di decodifica copertine (cover_worker)
# Causa: image_decode_ffmpeg() non aveva alcun lock, ma 4 worker la chiamavano in
# parallelo (PNG non-baseline, WebP, JPEG progressivi, file grandi). FFmpeg qui non e'
# thread-safe per decodifiche concorrenti -> corruzione di memoria -> SIGSEGV rip=0x0 /
# SIGILL. I due mutex esistenti (hd_mx per le HD, heavy_mx per le copertine pesanti)
# proteggevano percorsi diversi ma NON la decodifica FFmpeg condivisa.
# Correzione: un unico mutex attorno a tutta image_decode_ffmpeg: non ne gira mai piu'
# di una alla volta. Le copertine normali (nanojpeg, png nativo) restano parallele.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/psplay/image_ff.cpp')
s = rep(s, '''#include "psplay/plog.hpp"
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}''', '''#include "psplay/plog.hpp"
#include <pthread.h>
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}''')
s = rep(s, '''bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h)
{
    std::FILE *f = std::fopen(path.c_str(), "rb");''', '''// v7.81: una sola decodifica FFmpeg alla volta. FFmpeg qui non e' thread-safe per
// decodifiche concorrenti; 4 cover_worker in parallelo corrompevano la memoria (crash
// SIGSEGV rip=0x0 / SIGILL). La guardia si rilascia da sola a ogni return.
struct FfLock {
    FfLock() { static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; mx = &m; ::pthread_mutex_lock(mx); }
    ~FfLock() { ::pthread_mutex_unlock(mx); }
    pthread_mutex_t *mx;
};

bool image_decode_ffmpeg(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h)
{
    FfLock ff_lock; // v7.81: serializza tutte le decodifiche FFmpeg
    std::FILE *f = std::fopen(path.c_str(), "rb");''')
save('src/psplay/image_ff.cpp', s)
print('patch_v781_a_ffmpeg_lock: ok')
