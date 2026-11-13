# v8.42 (a): the browser-check crash loop (logs of v8.41)
#  1. Crash (4x, SIGSEGV rip 0x0, main thread, flight recorder: update > dl_tick): once a second
#     dlres_tick called pp_bck_resolve_url() ON THE MAIN THREAD - a full HTTPS request with ~9 KB
#     of buffers plus the TLS handshake on top of the whole UI call chain. The log shows it entering
#     the resolve and never reaching its first request line. Everywhere else this code runs in
#     worker threads with 1 MB stacks. It now runs in a worker thread (one at a time); the result
#     comes back to the main thread. Also: no more UI freeze of hundreds of ms every second.
#  2. The loop: at every start probe_tick found the old download still waiting for the browser
#     check (kept by the background service) and opened the browser by itself. The browser now
#     opens on its own only for downloads started in this session; older ones only get a note.
#  3. Fastest mirror (v8.39) picked vikingfile: its HTML page is 585 KB, over the 256 KB "real
#     data" limit. Pages are now recognised by their content (<html, <!doctype, <head) and go
#     after the measured mirrors.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# 1. resolve in a worker
s = rep(s, '''                if (pp_bck_running() && pp_bck_resolve_url(dlcap_url_.c_str(), resolved, sizeof(resolved)) == 0 && resolved[0])''', '''                // v8.42: resolve in a worker thread (on the main thread it crashed and froze the UI)
                {
                    std::pair<std::string, std::string> got;
                    {
                        std::lock_guard<std::mutex> lk(bckres_mx_);
                        got.swap(bckres_done_);
                    }
                    if (!got.second.empty() && got.first == dlcap_url_)
                        std::snprintf(resolved, sizeof(resolved), "%s", got.second.c_str());
                    else if (pp_bck_running() && !bckres_busy_.exchange(true))
                    {
                        const std::string u = dlcap_url_;
                        std::thread([this, u] {
                            psplay::log::thread_enter("bck_resolve");
                            char out[1024] = {0};
                            if (pp_bck_resolve_url(u.c_str(), out, sizeof(out)) == 0 && out[0])
                            {
                                std::lock_guard<std::mutex> lk(bckres_mx_);
                                bckres_done_ = {u, out};
                            }
                            bckres_busy_.store(false);
                        }).detach();
                    }
                }
                if (resolved[0])''')
s = rep(s, '''    // ================= v8.41: two-pane file manager =================''', '''    // v8.42: browser-cookie resolve in a worker thread
    std::mutex bckres_mx_;
    std::pair<std::string, std::string> bckres_done_; // url, resolved link
    std::atomic<bool> bckres_busy_{false};
    // ================= v8.41: two-pane file manager =================''')
# 2. no browser on its own for downloads of earlier sessions
s = rep(s, '''            if (dlcap_on_) continue; // un captcha alla volta
            pp_dl_remove(d.id);
            dlcap_start(burl, dir, blabel);''', '''            if (shop_started_.find(burl) == shop_started_.end()) // v8.42: from an earlier session
            {
                store_note_ = blabel + T(" needs a check in the browser: start it again from the Shop",
                                         " richiede una verifica nel browser: riavvialo dallo Shop");
                PPL_I("dl", "browser check needed for %s (earlier session): not opened on its own", blabel.c_str());
                continue;
            }
            if (dlcap_on_) continue; // un captcha alla volta
            pp_dl_remove(d.id);
            dlcap_start(burl, dir, blabel);''')
# 3. pages are not data
s = rep(s, '''                if ((st == 200 || st == 206) && body.size() >= 256 * 1024)
                    measured.push_back({urls[i], body.size() / 1.024 / ms});''', '''                std::string head = body.substr(0, 4096); // v8.42: a host page is not data, whatever its size
                for (char &c : head) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const bool page = head.find("<html") != std::string::npos || head.find("<!doctype") != std::string::npos ||
                                  head.find("<head") != std::string::npos;
                if ((st == 200 || st == 206) && body.size() >= 256 * 1024 && !page)
                    measured.push_back({urls[i], body.size() / 1.024 / ms});''')
save('src/concepts/psplay.cpp', s)
print('patch_v842_a_captcha_loop: ok')
