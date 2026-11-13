#pragma once
#include <string>
#define PPL_W(tag, ...) ((void)0)
#define PPL_I(tag, ...) ((void)0)
namespace psplay {
namespace log { inline void add_secret(const char *) {} inline void add_secret(const std::string &) {} inline void thread_enter(const char *) {} }
inline const char *dp(const std::string &p) { static thread_local std::string s; s = p; return s.c_str(); }
}
