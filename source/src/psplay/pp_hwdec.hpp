/*
 * pp_hwdec.hpp — PS Play v1.005: hardware H.264/HEVC decode via sceVideodec2.
 *
 * Ported from ProsperoWeb (src/frontend/ps5/ps5_hwdec.cpp, GPL-3.0), adapted
 * for PS Play's ffmpeg video engine. ProsperoWeb credits VLC for PS5, the
 * Stremio PS5 port and OpenNOW-PS5 for the sceVideodec2 structure layouts.
 *
 * What this provides: a self-contained C++ decoder that takes H.264 or HEVC
 * access units (Annex-B, the form ffmpeg's bitstream filter produces) and
 * returns NV12 pictures decoded by the console's video hardware. The console
 * does only 8-bit H.264 and HEVC in hardware; everything else (VP9, AV1,
 * 10-bit) must stay on ffmpeg's software path.
 *
 * Usage in the video engine:
 *   PpHwDecoder hw;
 *   if (hw.open(codec_id, width, height))  // returns false → use ffmpeg
 *       ... hw.decode(au, size, pts, out_nv12) ...
 *   else
 *       ... existing avcodec_send_packet / receive_frame ...
 *
 * Safety: every console call is guarded. If libSceVideodec2 is missing, a
 * query is refused, or a decode returns a fatal code, open()/decode() report
 * failure and the caller falls back to software — the video keeps playing.
 * This matters because ProsperoWeb only verified the path on firmware 13.42.
 */
#pragma once

#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <sys/mman.h>
#include <sys/types.h>

// v1.005 build 32: ONLY functions PS Play already imports (app_heap.c, voice.hpp, pkginstall.hpp) - build 31
// added dlopen/dlsym/sceSysmoduleLoadModule/sceKernelAllocateDirectMemory/sceKernelMunmap, which PS Play never
// imported before. The decoder library is loaded the way PS Play loads every system module.
extern "C" {
int sceKernelAllocateMainDirectMemory(size_t len, size_t alignment, int type, off_t *phys);
int sceKernelMapDirectMemory(void **addr, size_t len, int prot, int flags, off_t phys, size_t alignment);
int sceKernelReleaseDirectMemory(off_t start, size_t len);
int32_t sceKernelLoadStartModule(const char *name, size_t argc, const void *argv, uint32_t flags, void *pOpt, int *pRes);
int32_t sceKernelDlsym(int32_t handle, const char *symbol, void **addr);
}

namespace psplay {

// ffmpeg codec IDs we care about (values from libavcodec/codec_id.h; declared
// here to avoid pulling ffmpeg headers into this file).
enum { PP_AV_CODEC_H264 = 27, PP_AV_CODEC_HEVC = 173 };

// An NV12 picture the decoder produced. Pixels live in the decoder's frame
// store; valid until the next decode()/flush() of the same decoder.
struct PpNv12 {
    const std::uint8_t *y = nullptr;
    const std::uint8_t *uv = nullptr;
    int y_pitch = 0;
    int uv_pitch = 0;
    int width = 0;
    int height = 0;
    bool valid = false;
};

class PpHwDecoder {
  public:
    PpHwDecoder() = default;
    ~PpHwDecoder() { close(); }
    PpHwDecoder(const PpHwDecoder &) = delete;
    PpHwDecoder &operator=(const PpHwDecoder &) = delete;

    // Try to open a hardware decoder for this codec and size.
    // Returns false if HW is unavailable or the codec/size is unsupported;
    // the caller must then use the software path.
    bool open(int av_codec_id, int width, int height) {
        close();
        if (av_codec_id != PP_AV_CODEC_H264 && av_codec_id != PP_AV_CODEC_HEVC)
            return false;  // only 8-bit AVC/HEVC in hardware
        if (!ensure_api())
            return false;
        avc_ = av_codec_id == PP_AV_CODEC_H264;
        width_ = width;
        height_ = height;
        // Rounded to 16, clamped 1080p..4K (smaller sizes are refused by the HW).
        const int w = clampi((maxi(width_, 1) + 15) & ~15, 1920, 3840);
        const int h = clampi((maxi(height_, 1) + 15) & ~15, 1088, 2176);
        if (width_ > 3840 || height_ > 2176)
            return false;
        slots_ = (w <= 1920 && h <= 1088) ? kSlotsUpTo1080p : kSlots4K;
        const std::uint32_t codec = avc_ ? kCodecAvc : kCodecHevc;
        struct Try { std::uint32_t profile, level, depth; };
        std::vector<Try> tries =
            avc_ ? std::vector<Try>{{100, 52, 4}, {100, 51, 4}, {100, 52, 1}, {100, 51, 1}}
                 : std::vector<Try>{{1, 153, 4}, {1, 156, 4}, {2, 153, 4}, {1, 153, 1}, {2, 153, 1}};
        for (const Try &t : tries) {
            config_ = make_config(codec, t.profile, t.level, w, h, t.depth);
            if (bring_up() == 0) { ok_ = true; return true; }
        }
        teardown();
        return false;
    }

    bool is_open() const { return ok_; }

    // Decode one Annex-B access unit. On a shown picture, fills out and returns
    // true. Returns false on a skipped/queued AU (no output yet) or an error;
    // out.valid distinguishes "no picture" from "fatal" via fatal().
    bool decode(const std::uint8_t *au, std::size_t size, std::int64_t pts, PpNv12 &out) {
        out = PpNv12{};
        if (!ok_ || !api_.decode) return false;
        const int target = (target_++ % slots_);
        Mem &slot = au_[static_cast<std::size_t>(au_next_)];
        au_next_ = (au_next_ + 1) % kAuSlots;
        if (size > slot.len) {
            release(slot);
            if (!alloc_direct(slot, size, kPage)) { fatal_ = true; return false; }
        }
        std::memcpy(slot.addr, au, size);
        InputData in{};
        in.this_size = sizeof(in);
        in.au = slot.addr;
        in.au_size = size;
        in.pts = static_cast<std::uint64_t>(pts);
        in.dts = UINT64_MAX;
        FrameBuffer fb = frame_buffer(target);
        OutputInfo oi{};
        oi.this_size = sizeof(oi);
        const int rc = api_.decode(decoder_, &in, &fb, &oi);
        if (rc != 0) {
            // 0x811D01xx = fatal hardware/state error.
            if ((static_cast<std::uint32_t>(rc) & 0xFFFFFF00u) == 0x811D0100u) fatal_ = true;
            return false;
        }
        if (!oi.valid || oi.error) return false;
        // 16-bit (10-bit) pictures: pitch_bytes == 2*pitch samples. We only do 8-bit.
        if (oi.pitch_bytes >= oi.pitch * 2 && oi.pitch > 0) { fatal_ = true; return false; }
        std::uint8_t *buffer = static_cast<std::uint8_t *>(oi.buffer);
        out.y = buffer;
        out.uv = buffer + static_cast<std::size_t>(oi.pitch_bytes) * oi.height;
        out.y_pitch = static_cast<int>(oi.pitch_bytes);
        out.uv_pitch = static_cast<int>(oi.pitch_bytes);
        out.width = static_cast<int>(oi.width);
        out.height = static_cast<int>(oi.height);
        // Crop coded padding (e.g. 1088→1080) to the container's size when close.
        if (width_ > 0 && height_ > 0 && width_ <= out.width && height_ <= out.height &&
            out.width - width_ < 32 && out.height - height_ < 32) {
            out.width = width_;
            out.height = height_;
        }
        out.width &= ~1;
        out.height &= ~1;
        out.valid = true;
        return true;
    }

    bool fatal() const { return fatal_; }

    void close() {
        if (decoder_ && api_.delete_decoder) api_.delete_decoder(decoder_);
        decoder_ = nullptr;
        teardown();
        ok_ = false;
        fatal_ = false;
        target_ = 0;
        au_next_ = 0;
    }

  private:
    // ── sceVideodec2 structures (layouts from the ports above) ──────────────
    struct ComputeMemoryInfo { std::uint64_t this_size; std::uint64_t cpu_gpu_size; void *cpu_gpu; };
    struct ComputeConfigInfo {
        std::uint64_t this_size; std::uint16_t pipe_id; std::uint16_t queue_id;
        std::uint8_t check_memory_type; std::uint8_t r0; std::uint16_t r1;
    };
    struct DecoderConfigInfo {
        std::uint64_t this_size; std::uint32_t resource_type; std::uint32_t codec_type;
        std::uint32_t profile; std::uint32_t max_level; std::int32_t max_width;
        std::int32_t max_height; std::int32_t max_dpb_frames; std::uint32_t pipeline_depth;
        void *compute_queue; std::uint64_t cpu_affinity; std::int32_t cpu_priority;
        std::uint32_t optimize_progressive; std::uint32_t check_memory_type; std::uint32_t reserved;
    };
    struct DecoderMemoryInfo {
        std::uint64_t this_size; std::uint64_t cpu_size; void *cpu; std::uint64_t gpu_size;
        void *gpu; std::uint64_t cpu_gpu_size; void *cpu_gpu; std::uint64_t max_frame_size;
        std::uint32_t frame_alignment; std::uint32_t reserved;
    };
    struct InputData {
        std::uint64_t this_size; void *au; std::uint64_t au_size; std::uint64_t pts;
        std::uint64_t dts; std::uint64_t attached;
    };
    struct FrameBuffer {
        std::uint64_t this_size; void *buffer; std::uint64_t buffer_size;
        std::uint8_t accepted; std::uint8_t reserved[7];
    };
    struct OutputInfo {
        std::uint64_t this_size; std::uint8_t valid; std::uint8_t error;
        std::uint8_t picture_count; std::uint8_t padding; std::uint32_t codec;
        std::uint32_t width; std::uint32_t pitch; std::uint32_t height; std::uint32_t reserved;
        void *buffer; std::uint64_t buffer_size; std::uint32_t frame_format; std::uint32_t pitch_bytes;
    };

    struct Api {
        int (*query_compute_memory)(ComputeMemoryInfo *) = nullptr;
        int (*allocate_compute_queue)(const ComputeConfigInfo *, const ComputeMemoryInfo *, void **) = nullptr;
        int (*release_compute_queue)(void *) = nullptr;
        int (*query_decoder_memory)(const DecoderConfigInfo *, DecoderMemoryInfo *) = nullptr;
        int (*create_decoder)(const DecoderConfigInfo *, const DecoderMemoryInfo *, void **) = nullptr;
        int (*delete_decoder)(void *) = nullptr;
        int (*decode)(void *, const InputData *, FrameBuffer *, OutputInfo *) = nullptr;
        int (*flush)(void *, FrameBuffer *, OutputInfo *) = nullptr;
        int (*reset)(void *) = nullptr;
    };

    struct Mem { void *addr = nullptr; std::size_t len = 0; std::int64_t start = -1; };

    static constexpr std::uint32_t kCodecAvc = 1;
    static constexpr std::uint32_t kCodecHevc = 0xEE049;
    static constexpr int kProtCpuRw = 0x03;
    static constexpr int kProtGpuRw = 0x30;
    static constexpr int kDirectMemoryType = 12;
    static constexpr std::size_t kPage = 0x4000;
    static constexpr int kSlotsUpTo1080p = 16;
    static constexpr int kSlots4K = 10;
    static constexpr int kAuSlots = 8;
    static constexpr std::size_t kAuSlotBytes = 4u << 20;

    static int maxi(int a, int b) { return a > b ? a : b; }
    static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
    static std::size_t pp_round_page(std::size_t n) { return (n + kPage - 1) & ~(kPage - 1); }

    // Load libSceVideodec2 once and resolve the API. A single shared compute
    // queue is allocated on first use.
    bool ensure_api() {
        static std::mutex s_lock;
        static Api s_api;
        static void *s_queue = nullptr;
        static Mem s_queue_mem;
        static int s_state = 0;  // 0 = untried, 1 = ok, -1 = unavailable
        std::lock_guard<std::mutex> lk(s_lock);
        if (s_state == 0) {
            s_state = init_shared(s_api, s_queue, s_queue_mem) ? 1 : -1;
        }
        if (s_state != 1) return false;
        api_ = s_api;
        queue_ = s_queue;
        return true;
    }

    template <typename Fn>
    static bool resolve(int32_t lib, const char *name, Fn &fn) {
        void *p = nullptr;
        if (sceKernelDlsym(lib, name, &p) != 0 || !p) return false;
        fn = reinterpret_cast<Fn>(p);
        return true;
    }

    static bool init_shared(Api &api, void *&queue, Mem &queue_mem) {
        int32_t lib = sceKernelLoadStartModule("/system/common/lib/libSceVideodec2.sprx", 0, nullptr, 0, nullptr, nullptr);
        if (lib < 0) lib = sceKernelLoadStartModule("libSceVideodec2.sprx", 0, nullptr, 0, nullptr, nullptr);
        if (lib < 0) return false;
        bool ok = resolve(lib, "sceVideodec2QueryComputeMemoryInfo", api.query_compute_memory) &&
                  resolve(lib, "sceVideodec2AllocateComputeQueue", api.allocate_compute_queue) &&
                  resolve(lib, "sceVideodec2ReleaseComputeQueue", api.release_compute_queue) &&
                  resolve(lib, "sceVideodec2QueryDecoderMemoryInfo", api.query_decoder_memory) &&
                  resolve(lib, "sceVideodec2CreateDecoder", api.create_decoder) &&
                  resolve(lib, "sceVideodec2DeleteDecoder", api.delete_decoder) &&
                  resolve(lib, "sceVideodec2Decode", api.decode) &&
                  resolve(lib, "sceVideodec2Flush", api.flush) &&
                  resolve(lib, "sceVideodec2Reset", api.reset);
        if (!ok) return false;
        // Allocate one compute queue shared by every decoder.
        ComputeMemoryInfo cmi{};
        cmi.this_size = sizeof(cmi);
        if (api.query_compute_memory(&cmi) != 0) return false;
        if (cmi.cpu_gpu_size) {
            queue_mem.len = pp_round_page(cmi.cpu_gpu_size);
            off_t start = 0;
            if (sceKernelAllocateMainDirectMemory(queue_mem.len, kPage, kDirectMemoryType, &start) != 0)
                return false;
            if (sceKernelMapDirectMemory(&queue_mem.addr, queue_mem.len, kProtCpuRw | kProtGpuRw,
                                         0, start, kPage) != 0) {
                sceKernelReleaseDirectMemory(start, queue_mem.len);
                return false;
            }
            queue_mem.start = start;
            cmi.cpu_gpu = queue_mem.addr;
        }
        ComputeConfigInfo cci{};
        cci.this_size = sizeof(cci);
        cci.check_memory_type = 1;
        if (api.allocate_compute_queue(&cci, &cmi, &queue) != 0) return false;
        return true;
    }

    bool alloc_direct(Mem &m, std::size_t len, std::size_t align) {
        m = Mem{};
        m.len = pp_round_page(len);
        align = align < kPage ? kPage : align;
        off_t start = 0;
        if (sceKernelAllocateMainDirectMemory(m.len, align, kDirectMemoryType, &start) != 0)
            return false;
        void *addr = nullptr;
        if (sceKernelMapDirectMemory(&addr, m.len, kProtCpuRw | kProtGpuRw, 0, start, align) != 0) {
            sceKernelReleaseDirectMemory(start, m.len);
            return false;
        }
        m.addr = addr;
        m.start = start;
        return true;
    }

    void release(Mem &m) {
        if (!m.addr) return;
        munmap(m.addr, m.len);
        if (m.start >= 0) sceKernelReleaseDirectMemory(m.start, m.len);
        m = Mem{};
    }

    DecoderConfigInfo make_config(std::uint32_t codec, std::uint32_t profile, std::uint32_t level,
                                  int w, int h, std::uint32_t depth) {
        DecoderConfigInfo c{};
        c.this_size = sizeof(c);
        c.resource_type = 1;
        c.codec_type = codec;
        c.profile = profile;
        c.max_level = level;
        c.max_width = w;
        c.max_height = h;
        c.max_dpb_frames = -1;
        c.pipeline_depth = depth;
        c.compute_queue = queue_;
        c.cpu_affinity = 0x3f;
        c.cpu_priority = 700;
        c.optimize_progressive = 1;
        return c;
    }

    int bring_up() {
        memory_ = DecoderMemoryInfo{};
        memory_.this_size = sizeof(memory_);
        int rc = api_.query_decoder_memory(&config_, &memory_);
        if (rc != 0) return rc;
        const std::size_t align = memory_.frame_alignment > kPage ? memory_.frame_alignment : kPage;
        frame_size_ = (memory_.max_frame_size + align - 1) & ~(align - 1);
        bool ok = (!memory_.cpu_size || alloc_direct(cpu_, memory_.cpu_size, kPage)) &&
                  (!memory_.gpu_size || alloc_direct(gpu_, memory_.gpu_size, kPage)) &&
                  (!memory_.cpu_gpu_size || alloc_direct(cpu_gpu_, memory_.cpu_gpu_size, kPage)) &&
                  frame_size_ > 0 &&
                  alloc_direct(frames_, frame_size_ * static_cast<std::size_t>(slots_), align);
        for (int i = 0; ok && i < kAuSlots; ++i)
            ok = alloc_direct(au_[static_cast<std::size_t>(i)], kAuSlotBytes, kPage);
        if (ok) {
            if (cpu_.addr) std::memset(cpu_.addr, 0, cpu_.len);
            if (gpu_.addr) std::memset(gpu_.addr, 0, gpu_.len);
            if (cpu_gpu_.addr) std::memset(cpu_gpu_.addr, 0, cpu_gpu_.len);
            std::memset(frames_.addr, 0x80, frames_.len);
            memory_.cpu = cpu_.addr;
            memory_.gpu = gpu_.addr;
            memory_.cpu_gpu = cpu_gpu_.addr;
            rc = api_.create_decoder(&config_, &memory_, &decoder_);
            if (rc == 0) {
                if (api_.reset) api_.reset(decoder_);
                return 0;
            }
            decoder_ = nullptr;
        } else {
            rc = -1;
        }
        teardown();
        return rc;
    }

    FrameBuffer frame_buffer(int target) const {
        FrameBuffer fb{};
        fb.this_size = sizeof(fb);
        fb.buffer = static_cast<std::uint8_t *>(frames_.addr) +
                    static_cast<std::size_t>(target) * frame_size_;
        fb.buffer_size = frame_size_;
        return fb;
    }

    void teardown() {
        for (Mem &m : au_) release(m);
        release(frames_);
        release(cpu_gpu_);
        release(gpu_);
        release(cpu_);
        frame_size_ = 0;
    }

    Api api_{};
    void *queue_ = nullptr;
    DecoderConfigInfo config_{};
    DecoderMemoryInfo memory_{};
    void *decoder_ = nullptr;
    Mem cpu_, gpu_, cpu_gpu_, frames_;
    Mem au_[kAuSlots];
    int au_next_ = 0;
    int target_ = 0;
    std::size_t frame_size_ = 0;
    int slots_ = kSlotsUpTo1080p;
    bool avc_ = true;
    bool ok_ = false;
    bool fatal_ = false;
    int width_ = 0;
    int height_ = 0;
};

}  // namespace psplay
