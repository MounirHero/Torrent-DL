#include "relay.inc"
#include <fcntl.h>
#include <vector>
#include <random>
// feeds a scrcpy-format byte stream (stdin) in random chunks into ppadb's media_out; the payloads go to a pipe -> stdout
int main(int argc, char **argv) {
    std::string all; char b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, stdin)) > 0) all.append(b, n);
    int fds[2]; if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) return 1;
    MStream st; st.kind = 1; st.client = fds[0];
    std::mt19937 rng(7); size_t pos = 0;
    std::string out;
    fcntl(fds[1], F_SETFL, O_NONBLOCK);
    while (pos < all.size()) {
        const size_t k = std::min(all.size() - pos, (size_t)(1 + rng() % 9000));   // ADB WRTE pieces of any size
        st.in.append(all, pos, k); pos += k;
        media_out(st);
        char r[65536]; ssize_t g; while ((g = read(fds[1], r, sizeof r)) > 0) out.append(r, (size_t)g);
    }
    char r[65536]; ssize_t g; while ((g = read(fds[1], r, sizeof r)) > 0) out.append(r, (size_t)g);
    fwrite(out.data(), 1, out.size(), stdout);
    fprintf(stderr, "frames %llu (key %llu, config %llu), %.1f KB video out, left in buffer %zu\n", g_vframes, g_vkeys, g_vcfgs, out.size() / 1024.0, st.in.size());
    return 0;
}
