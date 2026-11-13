// v8.72: voice commands - DualSense microphone (libSceAudioIn, loaded at run time) + Whisper (already in the app).
// Push to talk: the caller starts and stops; recognition runs on a worker; the text is collected with take().
#pragma once
#include "psplay/whisper_mem.hpp" // v8.99
extern "C" int pp_user_id(const char **source); // v8.99: initial, foreground or logged-in user
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <dirent.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>
#include "whisper/whisper.h"
#include "psplay/paths.hpp"
#include "psplay/plog.hpp"

extern "C" int32_t sceKernelLoadStartModule(const char *name, size_t argc, const void *argv, uint32_t flags, void *pOpt, int *pRes);
extern "C" int32_t sceKernelDlsym(int32_t handle, const char *symbol, void **addr);
extern "C" int sceUserServiceGetInitialUser(int *user);

namespace psplay
{
class Voice
{
  public:
    static Voice &get() { static Voice v; return v; }
    bool begin() // open the microphone and start capturing
    {
        if (rec_.load() || busy_.load()) return false;
        if (!load_module()) return false;
        if (!open_mic()) return false;
        { std::lock_guard<std::mutex> lk(mx_); pcm_.clear(); }
        rec_.store(true);
        capturing_.store(true);
        std::thread([this] {
            int16_t buf[256];
            const std::size_t cap = 16000 * 8; // at most 8 s
            while (rec_.load())
            {
                const int n = in_(h_, buf);
                if (n <= 0) { PPL_W("voice", "sceAudioInInput -> %d", n); break; }
                int peak = 0;
                std::lock_guard<std::mutex> lk(mx_);
                for (int i = 0; i < n && pcm_.size() < cap; ++i)
                {
                    pcm_.push_back(buf[i] / 32768.0f);
                    peak = std::max(peak, std::abs(static_cast<int>(buf[i])));
                }
                level_.store(peak);
            }
            capturing_.store(false);
        }).detach();
        return true;
    }
    void end(const std::string &lang) // stop and recognise on a worker
    {
        if (!rec_.exchange(false)) return;
        busy_.store(true);
        std::thread([this, lang] {
            while (capturing_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if (h_ >= 0 && close_) close_(h_);
            h_ = -1;
            std::vector<float> pcm;
            { std::lock_guard<std::mutex> lk(mx_); pcm.swap(pcm_); }
            std::string text, err;
            if (pcm.size() < 16000 / 4) err = "too short";
            else if (!ensure_model()) err = model_err_.empty() ? "no Whisper model in /data/ps_play/whisper" : model_err_; // v8.99
            else
            {
                if (pcm.size() < 16000) pcm.resize(16000, 0.0f); // whisper wants at least 1 s
                whisper_full_params wp = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
                wp.n_threads = 6;
                wp.print_progress = wp.print_realtime = wp.print_timestamps = wp.print_special = false;
                wp.language = lang.c_str();
                wp.single_segment = true;
                wp.no_context = true;
                wp.suppress_blank = true;
                if (whisper_full(ctx_, wp, pcm.data(), static_cast<int>(pcm.size())) == 0)
                    for (int k = 0; k < whisper_full_n_segments(ctx_); ++k) text += whisper_full_get_segment_text(ctx_, k);
                else err = "recognition failed";
            }
            PPL_I("voice", "%.1f s of audio -> \"%s\" %s", pcm.size() / 16000.0, text.c_str(), err.c_str());
            std::lock_guard<std::mutex> lk(mx_);
            result_ = text; err_ = err; have_ = true;
            busy_.store(false);
        }).detach();
    }
    bool take(std::string &text, std::string &err)
    {
        std::lock_guard<std::mutex> lk(mx_);
        if (!have_) return false;
        have_ = false; text = result_; err = err_;
        return true;
    }
    bool recording() const { return rec_.load(); }
    bool busy() const { return busy_.load(); }
    float level() const { return std::min(1.0f, level_.load() / 12000.0f); }
    const std::string &error() const { return last_err_; }

  private:
    typedef int (*Open_t)(int, unsigned, unsigned, unsigned, unsigned, unsigned);
    typedef int (*Input_t)(int, void *);
    typedef int (*Close_t)(int);
    int32_t mod_ = -1;
    Open_t open_ = nullptr;
    Input_t in_ = nullptr;
    Close_t close_ = nullptr;
    int h_ = -1;
    std::atomic<bool> rec_{false}, busy_{false}, capturing_{false};
    std::atomic<int> level_{0};
    std::mutex mx_;
    std::vector<float> pcm_;
    std::string result_, err_, last_err_;
    bool have_ = false;
    whisper_context *ctx_ = nullptr;
    bool load_module()
    {
        if (open_ && in_ && close_) return true;
        for (const char *p : {"/system/common/lib/libSceAudioIn.sprx", "/system/priv/lib/libSceAudioIn.sprx"})
        {
            mod_ = sceKernelLoadStartModule(p, 0, nullptr, 0, nullptr, nullptr);
            PPL_I("voice", "load %s -> 0x%08X", p, static_cast<unsigned>(mod_));
            if (mod_ >= 0) break;
        }
        if (mod_ < 0) { last_err_ = "microphone module not available"; return false; }
        sceKernelDlsym(mod_, "sceAudioInOpen", reinterpret_cast<void **>(&open_));
        sceKernelDlsym(mod_, "sceAudioInInput", reinterpret_cast<void **>(&in_));
        sceKernelDlsym(mod_, "sceAudioInClose", reinterpret_cast<void **>(&close_));
        if (!open_ || !in_ || !close_) { last_err_ = "microphone functions not found"; PPL_W("voice", "dlsym open %p input %p close %p", (void *)open_, (void *)in_, (void *)close_); return false; }
        return true;
    }
    bool open_mic() // the right input type for the DualSense on the PS5 is not documented: try the known ones, log each
    {
        int user = pp_user_id(nullptr); // v8.99
        static int good_user = -2, good_type = -1;
        if (good_type >= 0) { h_ = open_(good_user, static_cast<unsigned>(good_type), 0, 256, 16000, 0); if (h_ >= 0) return true; }
        for (const int u : {user, 255})
            for (const unsigned type : {0u, 1u, 2u, 5u})
            {
                h_ = open_(u, type, 0, 256, 16000, 0);
                PPL_I("voice", "sceAudioInOpen(user %d, type %u, 16 kHz mono) -> 0x%08X", u, type, static_cast<unsigned>(h_));
                if (h_ >= 0) { good_user = u; good_type = static_cast<int>(type); return true; }
            }
        last_err_ = "no microphone (is the controller's mic muted?)";
        return false;
    }
    std::string model_err_; // v8.99: why the model was not loaded
    bool ensure_model() // the smallest model (tiny before base) answers fastest
    {
        if (ctx_) return true;
        const std::string dir = psplay::dp("/data/ps_play/whisper");
        std::string best;
        long long best_sz = -1;
        if (DIR *d = ::opendir(dir.c_str()))
        {
            while (dirent *e = ::readdir(d))
            {
                const std::string n = e->d_name;
                if (n.size() < 5 || n.compare(n.size() - 4, 4, ".bin") != 0) continue;
                struct stat st {};
                if (::stat((dir + "/" + n).c_str(), &st) != 0) continue;
                if (best_sz < 0 || st.st_size < best_sz) { best = n; best_sz = st.st_size; }
            }
            ::closedir(d);
        }
        std::string model_dir = dir;
        if (best.empty()) // v9.84: the model PS Play ships in its assets
        {
            model_dir = psplay::dp("/data/ps_play/appassets/whisper");
            struct stat st {};
            if (::stat((model_dir + "/ggml-tiny.bin").c_str(), &st) == 0 && st.st_size > 0) best = "ggml-tiny.bin";
        }
        if (best.empty()) return false;
        if (!psplay::whisper_memory_ok(model_dir + "/" + best, model_err_)) // v8.99: ggml aborts the app on a failed allocation
        {
            PPL_W("voice", "model %s not loaded: %s", best.c_str(), model_err_.c_str());
            return false;
        }
        model_err_.clear();
        whisper_context_params cp = whisper_context_default_params();
        cp.use_gpu = false;
        ctx_ = whisper_init_from_file_with_params((model_dir + "/" + best).c_str(), cp); // v9.84: the user's folder or the shipped one
        PPL_I("voice", "model %s: %s", best.c_str(), ctx_ ? "ok" : "FAILED");
        return ctx_ != nullptr;
    }
};
} // namespace psplay
