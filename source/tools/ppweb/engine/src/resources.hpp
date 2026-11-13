// ppengine - resources: URL resolution, a fetch interface (network on the console, files in tests) and decoded images.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <functional>
#include <cstdint>

namespace ppe {

std::string resolve_url(const std::string &base, const std::string &ref);   // RFC 3986 reference resolution (practical)

struct Image {
    int w = 0, h = 0;
    std::vector<uint32_t> px;          // premultiplied ARGB32 (0xAARRGGBB, native order), w * h
    bool vector_svg = false; std::string svg_source;   // an SVG file: drawn by the SVG painter
    double svg_w = 0, svg_h = 0;
};
using ImagePtr = std::shared_ptr<Image>;
bool decode_image(const std::string &bytes, Image &out);   // PNG / JPEG / WebP / GIF (first frame) / SVG (sized)

class Resources {
public:
    std::function<bool(const std::string &url, std::string &bytes)> fetch;   // the transport
    ImagePtr image(const std::string &url);       // decoded and cached (nullptr: not available)
    bool text(const std::string &url, std::string &out) { return fetch && fetch(url, out); }
private:
    std::map<std::string, ImagePtr> images_;
};

} // namespace ppe
