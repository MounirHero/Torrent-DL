// b51: WOFF2 web fonts -> TrueType bytes FreeType can open (google/woff2 + the brotli decoder, both MIT,
// vendored in tools/ppweb/woff2 and tools/ppweb/brotli). Most sites ship their fonts - icons too - only as WOFF2.
#include <woff2/decode.h>
#include <woff2/output.h>
#include <cstdlib>
#include <cstring>
#include <string>
extern "C" int ppweb_woff2_to_ttf(const unsigned char *data, int len, unsigned char **out, int *out_len) {
    if (!data || len < 48 || std::memcmp(data, "wOF2", 4) != 0) return 0;
    const size_t want = woff2::ComputeWOFF2FinalSize(data, (size_t)len);
    if (want == 0 || want > (32u << 20)) return 0;
    std::string buf(std::min(want, (size_t)(32u << 20)), '\0');
    woff2::WOFF2StringOut o(&buf);
    o.SetMaxSize(32u << 20);
    if (!woff2::ConvertWOFF2ToTTF(data, (size_t)len, &o)) return 0;
    const size_t n = o.Size();
    *out = static_cast<unsigned char *>(std::malloc(n));
    if (!*out) return 0;
    std::memcpy(*out, buf.data(), n);
    *out_len = (int)n;
    return 1;
}
