#include "relay.inc"
#include <fcntl.h>
#include <random>
#include <thread>
#include <atomic>
// PS Play joins late: the first 50 frames go by with no client (ppadb keeps the config + the frames since the last key
// frame - what accept_client sends first), then the client joins and gets the rest live
int main() {
    std::string all; char b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, stdin)) > 0) all.append(b, n);
    MStream st; st.kind = 1; st.client = -1;
    std::mt19937 rng(3); size_t pos = 0; std::string out;
    int fds[2]; socketpair(AF_UNIX, SOCK_STREAM, 0, fds);
    std::thread reader([&] { char r[65536]; ssize_t g; while ((g = read(fds[1], r, sizeof r)) > 0) out.append(r, (size_t)g); });   // PS Play's side
    while (pos < all.size()) {
        const size_t k = std::min(all.size() - pos, (size_t)(1 + rng() % 9000));
        st.in.append(all, pos, k); pos += k;
        media_out(st);
        if (st.client < 0 && g_vframes >= 50) {   // the join, as accept_client does it
            st.client = fds[0];
            if (!g_vcfg.empty()) send_all_fd(st.client, g_vcfg.data(), g_vcfg.size());
            if (!g_vgop.empty()) send_all_fd(st.client, g_vgop.data(), g_vgop.size());
            fprintf(stderr, "joined after %llu frames: config %zu B + %zu B since the last key frame\n", g_vframes, g_vcfg.size(), g_vgop.size());
            g_vgop.clear();
        }
    }
    shutdown(fds[0], SHUT_WR); reader.join();
    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
