// ps5-homebrew-ui - Audio output thread through sceAudioOut.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform/ps5/audio_out.hpp"

#include "platform/ps5/system.hpp"

#include "audio/bt_route.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

extern "C"
{
    int sceAudioOutInit(void);
    int sceAudioOutOpen(int user, int type, int index, unsigned int grain_frames,
                        unsigned int frequency, unsigned int format);
    int sceAudioOutOutput(int handle, const void *samples);
    struct PadOutParam { int handle; const void *ptr; };            // v9.87: SceAudioOutOutputParam
    int sceAudioOutOutputs(PadOutParam *param, unsigned int num);
    int sceAudioOutSetVolume(int handle, int flag, int *vol);
    int pp_user_id(const char **source);
    int sceAudioOutClose(int handle);
}

namespace hui::ps5
{

namespace
{

constexpr int kAlreadyInitialized = static_cast<int>(0x8026000e);
constexpr int kSystemUser = 0xff;
constexpr int kPortMain = 0;
constexpr unsigned int kFormatS16Stereo = 1;
constexpr unsigned int kFormatS16Mono = 0;  // v9.87: the controller's speaker is mono
constexpr int kPortPadSpeaker = 4;          // SCE_AUDIO_OUT_PORT_TYPE_PADSPK
std::atomic<int> g_pad_spk_mode{0};         // 0 off, 1 TV and controller, 2 controller only
std::atomic<float> g_pad_spk_vol{0.6f};

// v9.74: sends the final mixer output (S16 stereo 48 kHz) to the Bluetooth helper (127.0.0.1:2128). While it works the TV gets silence.
class BtTap
{
  public:
    ~BtTap() { close_fd(); }
    bool send(const void *data, std::size_t bytes)
    {
        if (fd_ < 0)
        {
            timespec ts{};
            clock_gettime(CLOCK_MONOTONIC, &ts);
            const long now = ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
            if (now - last_try_ < 1000) return false;
            last_try_ = now;
            fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
            if (fd_ < 0) return false;
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_port = htons(2128);
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (::connect(fd_, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) { close_fd(); return false; }
            int one = 1;
            ::setsockopt(fd_, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
            ::fcntl(fd_, F_SETFL, ::fcntl(fd_, F_GETFL, 0) | O_NONBLOCK);
            stall_ = 0;
            sys::log("[HUI] audio: headset tap connected");
        }
        const char *p = static_cast<const char *>(data);
        std::size_t left = bytes;
        for (int tries = 0; left > 0 && tries < 3; ++tries)
        {
            const ssize_t n = ::send(fd_, p, left, 0);
            if (n > 0) { p += n; left -= static_cast<std::size_t>(n); stall_ = 0; continue; }
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            {
                if (left == bytes) { if (++stall_ > 300) { close_fd(); return false; } return true; } // helper busy: drop this grain
                usleep(1000);
                continue;
            }
            close_fd();
            return false;
        }
        if (left > 0) close_fd(); // a half frame would misalign the stream: reconnect
        return fd_ >= 0 || left == 0;
    }
    void close_fd()
    {
        if (fd_ >= 0) { ::close(fd_); fd_ = -1; }
    }

  private:
    int fd_ = -1, stall_ = 0;
    long last_try_ = -10000;
};

} // namespace

AudioOut::~AudioOut()
{
    stop();
}

bool AudioOut::start(audio::Mixer &mixer)
{
    const int init = sceAudioOutInit();
    if (init != 0 && init != kAlreadyInitialized)
    {
        sys::log("[HUI] audio sceAudioOutInit=0x%08x", static_cast<unsigned>(init));
        return false;
    }
    handle_ = sceAudioOutOpen(kSystemUser, kPortMain, 0, kGrainFrames, audio::kSampleRate,
                              kFormatS16Stereo);
    if (handle_ < 0)
    {
        sys::log("[HUI] audio sceAudioOutOpen=0x%08x", static_cast<unsigned>(handle_));
        handle_ = -1;
        return false;
    }
    mixer_ = &mixer;
    stop_.store(false);
    // Never name threads: pthread_setname_np hangs on this platform.
    if (pthread_create(&thread_, nullptr, &AudioOut::thread_main, this) != 0)
    {
        sys::log("[HUI] audio thread creation failed");
        sceAudioOutClose(handle_);
        handle_ = -1;
        return false;
    }
    running_ = true;
    sys::log("[HUI] audio open handle=%d grain=%d rate=%d", handle_, kGrainFrames,
             audio::kSampleRate);
    return true;
}

} // namespace hui::ps5 (reopened below)
extern "C" void hui_audio_set_pad_speaker(int mode, float volume) // v9.87: Settings > Controller
{
    hui::ps5::g_pad_spk_mode.store(mode < 0 ? 0 : mode > 2 ? 2 : mode);
    hui::ps5::g_pad_spk_vol.store(volume < 0.0f ? 0.0f : volume > 1.0f ? 1.0f : volume);
}
namespace hui::ps5
{
void *AudioOut::thread_main(void *self)
{
    static_cast<AudioOut *>(self)->run();
    return nullptr;
}

void AudioOut::run()
{
    alignas(64) std::int16_t grain[kGrainFrames * 2];
    alignas(64) std::int16_t mono[kGrainFrames]; // v9.87: the controller's speaker
    int pad = -1;
    int pad_retry = 0;
    BtTap tap;
    while (!stop_.load(std::memory_order_relaxed))
    {
        mixer_->render(grain, kGrainFrames);
        const int spk = g_pad_spk_mode.load(std::memory_order_relaxed);
        if (spk == 0 && pad >= 0) { sceAudioOutClose(pad); pad = -1; }
        if (spk != 0 && pad < 0 && --pad_retry <= 0) // opened for the signed-in user; retried every few seconds
        {
            const int user = pp_user_id(nullptr);
            pad = user < 0 ? -1 : sceAudioOutOpen(user, kPortPadSpeaker, 0, kGrainFrames, audio::kSampleRate, kFormatS16Mono);
            sys::log("[HUI] audio controller speaker user=0x%08x -> %d", static_cast<unsigned>(user), pad);
            if (pad < 0) { pad = -1; pad_retry = 1000; }
        }
        if (audio::g_bt_route.load(std::memory_order_relaxed)) // v9.74: audio only on the headset
        {
            if (tap.send(grain, sizeof grain)) std::memset(grain, 0, sizeof grain); // the TV stays silent while the helper takes the audio
        }
        else
            tap.close_fd();
        int rc;
        if (pad >= 0) // TV + controller in one call (both ports keep their timing)
        {
            const float v = g_pad_spk_vol.load(std::memory_order_relaxed);
            for (int i = 0; i < kGrainFrames; ++i)
                mono[i] = static_cast<std::int16_t>((static_cast<int>(grain[2 * i]) + grain[2 * i + 1]) / 2 * v);
            if (spk == 2) std::memset(grain, 0, sizeof grain); // controller only: the TV is silent
            PadOutParam out[2] = {{handle_, grain}, {pad, mono}};
            rc = sceAudioOutOutputs(out, 2);
        }
        else
            rc = sceAudioOutOutput(handle_, grain);
        if (rc < 0)
        {
            errors_.fetch_add(1, std::memory_order_relaxed);
            sys::sleep_us(5000);
            continue;
        }
        grains_.fetch_add(1, std::memory_order_relaxed);
    }
    sceAudioOutOutput(handle_, nullptr); // drain the queued grain
    if (pad >= 0) sceAudioOutClose(pad);
}

void AudioOut::stop()
{
    if (running_)
    {
        stop_.store(true);
        pthread_join(thread_, nullptr);
        running_ = false;
    }
    if (handle_ >= 0)
        sceAudioOutClose(handle_);
    handle_ = -1;
}

} // namespace hui::ps5
