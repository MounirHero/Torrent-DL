#include <cstdint>
#include <cstddef>
#include <cstdio>
struct PctPatch { std::uint16_t module, len; std::uint64_t offset; std::uint8_t on[64]; std::uint16_t off_len = 0, pad = 0; std::uint8_t off[64]; }; // PS Play (writer)
#pragma pack(push, 1)
typedef struct { uint16_t module; uint16_t len; uint64_t offset; uint8_t on[64]; uint16_t off_len, pad; uint8_t off[64]; } pct_patch;           // engine (reader)
#pragma pack(pop)
int main() {
  printf("PS Play writes : sizeof %zu, offset @%zu, on @%zu, off_len @%zu, off @%zu\n", sizeof(PctPatch), offsetof(PctPatch, offset), offsetof(PctPatch, on), offsetof(PctPatch, off_len), offsetof(PctPatch, off));
  printf("engine reads   : sizeof %zu, offset @%zu, on @%zu, off_len @%zu, off @%zu\n", sizeof(pct_patch), offsetof(pct_patch, offset), offsetof(pct_patch, on), offsetof(pct_patch, off_len), offsetof(pct_patch, off));
  PctPatch w{}; w.module = 0; w.len = 2; w.offset = 0x00A1B2C3; w.on[0] = 0x90; w.on[1] = 0x90; w.off_len = 2; w.off[0] = 0x89; w.off[1] = 0xC8;
  pct_patch r; static_assert(sizeof(r) <= sizeof(w)); __builtin_memcpy(&r, &w, sizeof r);
  printf("a cheat at offset 0x%llx (on 90 90, off 89 C8) is read by the engine as: offset 0x%llx, len %u, on %02X %02X, off_len %u\n",
         (unsigned long long)w.offset, (unsigned long long)r.offset, r.len, r.on[0], r.on[1], r.off_len);
}
