// PS Play Native GL v7.11 - motore di riproduzione (sostituisce il decoder v5-v7.10).
//
// Dall'ELF PS Play 3.0: pp_clock (importato invariato in src/ppcore) per il ritmo dei
// fotogrammi senza audio, e la struttura del media player: code di pacchetti separate,
// sottotitoli interni decodificati in battute, SRT esterni, scelta delle tracce.
// Non portata: l'uscita sceVideoOut dell'ELF (qui lo schermo e' di OpenGL).
//
// Cosa cambia rispetto al player v7.10:
//  - sincronizzazione: il fotogramma va a schermo quando il suo pts raggiunge il clock
//    dell'audio (posizione reale del mixer); prima ogni fotogramma usciva appena
//    decodificato mentre l'audio aveva ~2.7 s di buffer -> video in anticipo
//  - risoluzione piena fino a 1920x1080 (prima tutto ridotto a 960x540)
//  - decodifica video su un thread proprio con coda di pacchetti
//  - open() non blocca piu' la UI fino a 12 s: attende al massimo 1,5 s per gli
//    errori immediati, poi l'apertura continua in background
//  - seek preciso (scarta i fotogrammi prima del punto), posizione = clock reale
//  - tracce audio e sottotitoli selezionabili; sottotitoli testuali interni + SRT esterni
//  - error() protetto da mutex (prima std::string condivisa fra due thread)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace psplay
{

struct SubCue
{
    double t0 = 0, t1 = 0;
    std::string text;
};

struct MediaTrack
{
    int index = -1; // indice dello stream nel contenitore
    std::string lang, title, codec;
    bool text = true; // sottotitoli: false = bitmap (PGS/DVB), non disegnabili
};

// SRT -> battute (tempi in secondi). Tollera BOM, \r, numerazione mancante.
inline std::vector<SubCue> srt_parse(const std::string &src)
{
    std::vector<SubCue> out;
    std::size_t at = 0;
    if (src.compare(0, 3, "\xEF\xBB\xBF") == 0)
        at = 3;
    auto ts = [](const char *p, double &v) {
        int h = 0, m = 0, s = 0, ms = 0;
        if (std::sscanf(p, "%d:%d:%d%*[,.]%d", &h, &m, &s, &ms) < 3)
            return false;
        v = h * 3600.0 + m * 60.0 + s + ms / 1000.0;
        return true;
    };
    while (at < src.size())
    {
        const std::size_t arrow = src.find("-->", at);
        if (arrow == std::string::npos)
            break;
        std::size_t ls = src.rfind('\n', arrow);
        ls = ls == std::string::npos ? 0 : ls + 1;
        std::size_t le = src.find('\n', arrow);
        if (le == std::string::npos)
            break;
        SubCue c;
        if (!ts(src.c_str() + ls, c.t0) || !ts(src.c_str() + arrow + 3 + (src[arrow + 3] == ' '), c.t1))
        {
            at = le + 1;
            continue;
        }
        std::size_t p = le + 1;
        std::string text;
        while (p < src.size())
        {
            std::size_t e = src.find('\n', p);
            if (e == std::string::npos)
                e = src.size();
            std::string line = src.substr(p, e - p);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                line.pop_back();
            p = e + 1;
            if (line.empty())
                break;
            if (!text.empty())
                text += '\n';
            text += line;
        }
        // via i tag <i> <b> <font ...> e {\an8}
        std::string clean;
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == '<' || text[i] == '{')
            {
                const std::size_t close = text.find(text[i] == '<' ? '>' : '}', i);
                if (close != std::string::npos)
                {
                    i = close;
                    continue;
                }
            }
            clean += text[i];
        }
        if (!clean.empty() && c.t1 > c.t0)
        {
            c.text = clean;
            out.push_back(std::move(c));
        }
        at = p;
    }
    return out;
}

} // namespace psplay

#if !defined(__PROSPERO__)
// Anteprima host: niente ffmpeg, player finto che fallisce in modo pulito.
#include "audio/stream_ring.hpp"
#include <atomic>
namespace psplay
{
class VideoPlayer
{
  public:
    bool open(const std::string &, double = 0.0) { err_ = "not available in preview"; return false; }
    void close() {}
    void set_paused(bool) {}
    bool paused() const { return false; }
    std::string error() const { return err_; }
    bool grab_video(std::vector<unsigned char> &, int &, int &) { return false; }
    template <class Fn> bool grab_video_with(Fn &&) { return false; } // v1.004
    bool active() const { return false; }
    bool opening() const { return false; }
    void seek_rel(double) {}
    void seek_to(double) {}
    double position() const { return 0.0; }
    double duration() const { return 0.0; }
    const char *codec_v() const { return ""; }
    const char *codec_a() const { return ""; }
    void frame_size(int &w, int &h) { w = 0; h = 0; }
    void set_speed(double) {}
    double speed() const { return 1.0; }
    std::vector<MediaTrack> audio_tracks() const { return {}; }
    std::vector<MediaTrack> subtitle_tracks() const { return {}; }
    int audio_track() const { return -1; }
    int subtitle_track() const { return -1; }
    void select_audio(int) {}
    void select_subtitle(int) {}
    void set_sub_preference(const std::vector<std::string> &, bool) {}
    void load_external_subtitles(std::vector<SubCue>, const std::string &) {}
    bool subtitle_at(double, std::string &) const { return false; }
    std::vector<std::string> upcoming_subtitles(double, double) const { return {}; }
    std::string subtitle_source() const { return ""; }
    hui::audio::StreamRing ring_{1u << 15};

  private:
    std::string err_;
};
} // namespace psplay
#else
#include "psplay/video_engine_ps5.hpp"
#endif
