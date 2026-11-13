// PS Play: ggml's dynamic backend loading (ggml-backend-dl.cpp) uses dlopen to load extra compute backends
// (CUDA, Vulkan...) from files. PS Play only uses the CPU backend built into the library, so these say
// "no external backend" and dlopen is never linked.
#include "ggml-backend-dl.h"
dl_handle *dl_load_library(const fs::path &) { return nullptr; }
void *dl_get_sym(dl_handle *, const char *) { return nullptr; }
const char *dl_error() { return "dynamic backends are not used on the PS5"; }
