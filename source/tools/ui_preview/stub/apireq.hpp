#pragma once
#include <string>
namespace psplay {
// preview: no network
inline int api_req(const char *, const std::string &, const std::string &, const std::string &, std::string &body, int = 4 << 20) { body.clear(); return -1; }
}
