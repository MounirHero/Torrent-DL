# v9.24 (a): quick fixes from the user's list (v9.17 test).
#  1) FTP :2121 removed (user: not a real server reachable from other devices): Files sources entry, File Manager tile
#     feature, Settings row (taken out of the "Sharing & remote" subpage - the rows table is index-based, so the row
#     stays defined but hidden) and forced off at load, so it never starts.
#  2) Web panel: the "Classic panel" (legacy) links removed from the header and the More sheet.
#  3) IPTV: "Cross does not open the stream" - it does: the v9.17 log shows CONFIRM -> open -> "Server returned 404 Not
#     Found" (dead stream in the public list) and the video page silently returned to the list. The error is now kept
#     before video_.close() clears it and shown on the IPTV page: "Channel not available: <reason>".
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''                {"FTP :2121", "@ftp"},
''', '')
p = rep(p, '''{{"Copy/delete/ZIP", d}, {"Server FTP :2121", d}}''', '''{{"Copy/delete/ZIP", d}, {"Network folders", d}}''')
p = rep(p, '''        {24, 62, 94, 95, -1},''', '''        {62, 94, 95, -1}, // v9.24: FTP server (row 24) removed''')
p = rep(p, '''                ftp_on_ = v != 0;''', '''                ftp_on_ = false; // v9.24: the FTP server is gone (was: v != 0)
                (void)v;''')
p = rep(p, '''                iptv_preview_ = false;
                video_.close();
                if (context_.mixer)
                    context_.mixer->swap_stream(1, nullptr);
                playing_ = false;
                if (sx_return_)''', '''                iptv_preview_ = false;
                const std::string verr = video_.error(); // v9.24: kept before close() clears it
                video_.close();
                if (context_.mixer)
                    context_.mixer->swap_stream(1, nullptr);
                playing_ = false;
                if (from_iptv_ && !sx_return_ && !verr.empty())
                    iptv_note_ = std::string(T("Channel not available: ", "Canale non disponibile: ")) + verr +
                                 T(" - the stream is off or blocked in your country", " - lo stream e' spento o bloccato nel tuo paese");
                if (sx_return_)''')
save('src/concepts/psplay.cpp', p)
w = load('webui/index.html')
w = rep(w, '''  <a class="legacy" href="/legacy">Classic panel</a>\n''', '')
save('webui/index.html', w)
j = load('webui/app.js')
j = rep(j, '''<a class="item" href="/legacy">${icon('grid')}<div class="m"><div class="tt">Classic panel</div></div></a>''', '')
save('webui/app.js', j)
print('patch_v924_a_quick_fixes: ok')
