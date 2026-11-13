#pragma once
#include <cstdio>
#define PPL_I(tag, ...) (std::printf("[%s] ", tag), std::printf(__VA_ARGS__), std::printf("\n"))
#define PPL_W PPL_I
#define PPL_D(...) ((void)0)
