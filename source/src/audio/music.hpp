// ps5-homebrew-ui - Background music: a shuffled playlist of OGG Vorbis songs.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "audio/mixer.hpp"
#include "audio/stream_ring.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct stb_vorbis;

namespace hui::audio
{

// One Vorbis file decoded from memory. By default it loops forever (LOOPSTART
// / LOOPLENGTH comments pick the loop, else the whole file); a playlist song
// plays once instead and decode() reports the end by returning short.
class MusicTrack
{
  public:
    ~MusicTrack();

    // Takes the whole file; returns an error, or "" on success.
    // Formati: OGG Vorbis (48 kHz), MP3 e FLAC (ricampionati a 48 kHz).
    std::string open(std::string data);
    void set_looping(bool looping)
    {
        looping_ = looping;
    }
    // Decodes stereo frames into out (mono is duplicated). Returns fewer than
    // frames only at the end of a non-looping song or on a broken stream.
    int decode(float *out, int frames);

    // Streaming HTTP (MP3): scarica su thread dedicato e decodifica in linea.
    std::string open_stream(const std::string &url);
    bool is_stream() const { return stream_ != nullptr; }

    unsigned loop_start() const
    {
        return loop_start_;
    }
    unsigned loop_end() const
    {
        return loop_end_;
    }

    int decode_dr(float *out, int frames); // mp3/flac con ricampionamento lineare
    bool dr_refill();

  private:
    std::string data_;
    void *stream_ = nullptr; // HttpStream (download su thread dedicato)
    stb_vorbis *vorbis_ = nullptr;
    void *mp3_ = nullptr;  // drmp3 *
    void *flac_ = nullptr; // drflac *
    int src_rate_ = 48000;
    // ricampionatore lineare: posizione sorgente frazionaria + finestra stereo
    double rs_pos_ = 0.0;
    unsigned rs_begin_ = 0, rs_end_ = 0;
    bool rs_eof_ = false;
    std::vector<float> rs_buf_;
    int channels_ = 0;
    bool looping_ = true;
    unsigned position_ = 0; // sample frames decoded so far
    unsigned loop_start_ = 0;
    unsigned loop_end_ = 0; // exclusive
    std::vector<float> scratch_;
};

// Plays every song in the music folder one after another, with a short pause
// between them, then starts over. The order is shuffled once per app launch.
// Decoding runs on the caller's thread (pump, once per frame) about 0.7 s
// ahead of the audio thread; completion stings duck the music by 6 dB.
class MusicPlayer
{
  public:
    MusicPlayer();

    // Lists the songs in directory (*.ogg, in a shuffled order from seed) and
    // attaches the music stream to the mixer (call before the audio thread
    // starts). Returns how many songs were found.
    int init(Mixer &mixer, const std::string &directory, std::uint64_t seed);

    // Riproduce un file specifico sul deck 1 (ogg/mp3/flac; uso utente).
    bool play_file(Mixer &mixer, const std::string &path);
    // Riproduce uno stream http MP3 (web radio / IPTV audio) sul deck 1.
    bool play_stream(Mixer &mixer, const std::string &url, const std::string &name);
    void stop_file(Mixer &mixer);
    void set_paused(bool paused) { paused_ = paused; }
    bool paused() const { return paused_; }

    // Lowers the music under a sting for a moment.
    void duck();
    void pump(float dt);

    // The song playing now (file name without .ogg), or "".
    const std::string &current() const
    {
        return current_;
    }
    int songs() const
    {
        return static_cast<int>(playlist_.size());
    }
    // The shuffled play order (file names without .ogg).
    const std::vector<std::string> &playlist() const
    {
        return playlist_;
    }

  private:
    // Opens the next playable song; false when none of them can be played.
    bool next_song();
    void apply_gain(float seconds);

    Mixer *mixer_ = nullptr;
    std::string directory_;
    std::vector<std::string> playlist_;
    std::size_t next_ = 0; // index in playlist_ of the song after this one
    StreamRing ring_{1u << 16};
    std::unique_ptr<MusicTrack> track_;
    std::string current_;
    int gap_frames_ = 0; // silence still to write before the next song
    int failures_ = 0;   // songs in a row that could not be opened
    float duck_ = 0.0f;  // seconds of ducking left
    bool paused_ = false;
    std::vector<float> buffer_;
};

} // namespace hui::audio
