// v8.99: ggml loads a Whisper model in one block and aborts the whole app when an allocation fails (the voice-command
// crash: ggml-base.bin is 148 MB, the app's heap areas are 128 MB). Before loading, check that a block that big can be
// had at all; if not, the model is not loaded and the caller shows why.
#pragma once
#include <cstdlib>
#include <string>
#include <sys/stat.h>

namespace psplay
{
inline bool whisper_memory_ok(const std::string &path, std::string &why)
{
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0 || st.st_size <= 0) { why = "the Whisper model cannot be read"; return false; }
    const std::size_t size = static_cast<std::size_t>(st.st_size);
    const std::size_t need = size + size / 4 + (48u << 20); // weights + KV and compute buffers
    void *p = std::malloc(need);
    if (!p)
    {
        const std::string name = path.substr(path.find_last_of('/') + 1);
        why = "not enough memory for " + name + " (about " + std::to_string(need >> 20) + " MB): use ggml-tiny.bin";
        return false;
    }
    std::free(p);
    return true;
}
} // namespace psplay
