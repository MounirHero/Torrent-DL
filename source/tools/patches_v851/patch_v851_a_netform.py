# v8.51 (a): add network folders with a form (SMB or FTP), FTP browsing and playback
#  - "+ Add a network folder" opens a form: Type (SMB / FTP, Left/Right), Address, Port, Folder,
#    User, Password. Cross edits a field with the keyboard; empty port = 445 (SMB) / 21 (FTP);
#    the folder is optional for FTP (server root) and is the share name for SMB (needed there).
#    The password is shown as dots and percent-encoded in the saved address, so @ : / in it work.
#  - FTP folders (libcurl, already in the app) appear among the sources next to SMB shares; LIST is
#    parsed in Unix and MS-DOS format; videos and music play with FFmpeg's own ftp:// (seekable).
#  - pp_smb.c decodes the percent-encoded password before handing it to libsmb2.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
for f in ('pp_ftp.c', 'pp_ftp.h'):
    shutil.copyfile(os.path.join(HERE, 'files', f), os.path.join(ROOT, 'src/ppcore', f))
# ---- pp_smb.c: decode %XX in the password ----
c = load('src/ppcore/pp_smb.c')
c = rep(c, '''    snprintf(pass, pcap, "%.*s", (int)(at - colon - 1), colon + 1);
    memmove(colon, at, strlen(at) + 1); /* drop ":password" -> "user@host/..." */''', '''    snprintf(pass, pcap, "%.*s", (int)(at - colon - 1), colon + 1);
    memmove(colon, at, strlen(at) + 1); /* drop ":password" -> "user@host/..." */
    /* v8.51: the form saves the password percent-encoded (so @ : / work): decode it */
    {
        char *r = pass, *w = pass;
        while (*r)
        {
            if (r[0] == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2]))
            {
                char hx[3] = {r[1], r[2], 0};
                *w++ = (char)strtol(hx, NULL, 16);
                r += 3;
            }
            else *w++ = *r++;
        }
        *w = 0;
    }''')
c = rep(c, '#include <fcntl.h>', '#include <fcntl.h>\n#include <ctype.h>')
save('src/ppcore/pp_smb.c', c)
# ---- psplay.cpp ----
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    static bool is_smb(const std::string &p) { return p.rfind("smb://", 0) == 0; }''',
        '''    static bool is_smb(const std::string &p) { return p.rfind("smb://", 0) == 0 || p.rfind("ftp://", 0) == 0; } // v8.51: SMB or FTP
    static bool is_ftp(const std::string &p) { return p.rfind("ftp://", 0) == 0; }''')
s = rep(s, '''        return "PC: " + r;''', '''        return std::string(u.rfind("ftp://", 0) == 0 ? "FTP: " : "PC: ") + r; // v8.51''')
# up: an FTP folder's root is the saved address itself
s = rep(s, '''                if (is_smb(files_cwd_) && files_cwd_ == smb_share_root(files_cwd_)) // v8.50''',
        '''                const auto saved_net = smb_shares(); // v8.51: FTP roots are the saved addresses
                if (is_smb(files_cwd_) && (files_cwd_ == smb_share_root(files_cwd_) ||
                                           std::find(saved_net.begin(), saved_net.end(), files_cwd_) != saved_net.end())) // v8.50''')
# list: SMB or FTP
s = rep(s, '''        pp_smb_list(files_cwd_.c_str(), js, 256 * 1024);''', '''        if (is_ftp(files_cwd_)) pp_ftp_list(files_cwd_.c_str(), js, 256 * 1024); // v8.51
        else pp_smb_list(files_cwd_.c_str(), js, 256 * 1024);''')
# playback: FTP straight to FFmpeg
s = rep(s, '''                    const std::string url = "http://127.0.0.1:2124/smb?url=" + url_enc(full);''',
        '''                    std::string url = "http://127.0.0.1:2124/smb?url=" + url_enc(full);
                    if (is_ftp(full)) // v8.51: FFmpeg reads ftp:// itself (path escaped: spaces in names)
                    {
                        char fu[3600];
                        pp_ftp_url_escape(full.c_str(), fu, sizeof(fu));
                        url = fu;
                    }''')
# the add entry opens the form
s = rep(s, '''                e.name = T("+ Add a PC share", "+ Aggiungi condivisione PC");''', '''                e.name = T("+ Add a network folder (SMB / FTP)", "+ Aggiungi cartella di rete (SMB / FTP)");''')
s = rep(s, '''                if (files_cwd_.empty() && std::strcmp(root_target, "@smbadd") == 0) // v8.50: add a share
                {
                    kbd_open(63, feedback, "smb://");
                    return;
                }''', '''                if (files_cwd_.empty() && std::strcmp(root_target, "@smbadd") == 0) // v8.51: the form
                {
                    netform_open_ = true;
                    netform_sel_ = 1;
                    nf_type_ = 0;
                    nf_addr_.clear(); nf_port_.clear(); nf_folder_.clear(); nf_user_.clear(); nf_pass_.clear();
                    feedback.play(audio::Cue::modal_open, 0.85f);
                    return;
                }''')
# keyboard targets 64..68 fill the form
s = rep(s, '''        if (kbd_target_ == 63) // v8.50: add a PC share''', '''        if (kbd_target_ >= 64 && kbd_target_ <= 68) // v8.51: a field of the network-folder form
        {
            std::string v = q;
            while (!v.empty() && v.back() == ' ') v.pop_back();
            while (!v.empty() && v.front() == ' ') v.erase(0, 1);
            std::string *f[] = {&nf_addr_, &nf_port_, &nf_folder_, &nf_user_, &nf_pass_};
            *f[kbd_target_ - 64] = v;
            netform_open_ = true;
            return;
        }
        if (kbd_target_ == 63) // v8.50: add a PC share''')
impl = r'''    // ================= v8.51: network-folder form =================
    bool netform_open_ = false;
    int netform_sel_ = 1, nf_type_ = 0; // 0 SMB, 1 FTP
    std::string nf_addr_, nf_port_, nf_folder_, nf_user_, nf_pass_;
    std::string netform_url() const
    {
        std::string folder = nf_folder_;
        for (char &c : folder) if (c == '\\') c = '/';
        while (!folder.empty() && folder.front() == '/') folder.erase(0, 1);
        while (!folder.empty() && folder.back() == '/') folder.pop_back();
        std::string u = nf_type_ == 1 ? "ftp://" : "smb://";
        if (!nf_user_.empty())
        {
            u += url_enc(nf_user_);
            if (!nf_pass_.empty()) u += ":" + url_enc(nf_pass_);
            u += "@";
        }
        u += nf_addr_;
        if (!nf_port_.empty()) u += ":" + nf_port_;
        if (!folder.empty()) u += "/" + folder;
        return u;
    }
    void netform_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (kbd_open_) return;
        page_ate_back_ = true;
        if (input.is_pressed(Action::back)) { netform_open_ = false; feedback.play(audio::Cue::modal_close, 0.8f); return; }
        if (input.nav == Direction::down && netform_sel_ < 6) { ++netform_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (input.nav == Direction::up && netform_sel_ > 0) { --netform_sel_; feedback.play(audio::Cue::focus, 0.8f); }
        if (netform_sel_ == 0 && (input.nav == Direction::left || input.nav == Direction::right || input.is_pressed(Action::confirm)))
        {
            nf_type_ ^= 1;
            feedback.play(audio::Cue::toggle, 0.85f);
            return;
        }
        if (!input.is_pressed(Action::confirm)) return;
        if (netform_sel_ >= 1 && netform_sel_ <= 5)
        {
            const std::string *f[] = {&nf_addr_, &nf_port_, &nf_folder_, &nf_user_, &nf_pass_};
            kbd_open(63 + netform_sel_, feedback, *f[netform_sel_ - 1]);
            return;
        }
        // Save
        if (nf_addr_.empty()) { fm_flash_ = T("Write the address (IP or name) first", "Scrivi prima l'indirizzo (IP o nome)"); return; }
        if (nf_type_ == 0 && nf_folder_.empty())
        { fm_flash_ = T("SMB needs the shared folder's name", "Per SMB serve il nome della cartella condivisa"); return; }
        for (char ch : nf_port_)
            if (!std::isdigit(static_cast<unsigned char>(ch))) { fm_flash_ = T("The port must be a number", "La porta deve essere un numero"); return; }
        const std::string u = netform_url();
        auto v = smb_shares();
        if (std::find(v.begin(), v.end(), u) == v.end()) v.push_back(u);
        smb_save(v);
        netform_open_ = false;
        fm_flash_ = std::string(T("Added: ", "Aggiunta: ")) + smb_label(u);
        if (page_ == Page::files && files_cwd_.empty()) load_dir();
        feedback.play(audio::Cue::open, 0.9f);
    }
    void draw_netform(gfx::DrawList &list) const
    {
        if (!netform_open_ || page_ != Page::files || kbd_open_) return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x05070f, 0.6f));
        const Rect c{560, 170, 800, 740};
        list.shadow({c.x, c.y + 10, c.w, c.h}, 28, 30, Color::rgb(0x000000, 0.55f));
        list.rounded_rect(c, 26, Color::rgb(0x111522, 0.98f));
        ui::text(list, fonts.display, T("Network folder", "Cartella di rete"), c.x + 40, c.y + 70, 34, kWhite);
        const char *labels[] = {T("Type", "Tipo"), T("Address (IP or name)", "Indirizzo (IP o nome)"), T("Port", "Porta"),
                                nf_type_ == 0 ? T("Shared folder", "Cartella condivisa") : T("Folder (optional)", "Cartella (facoltativa)"),
                                T("User (optional)", "Utente (facoltativo)"), T("Password (optional)", "Password (facoltativa)")};
        const std::string dots(nf_pass_.size(), '*');
        const std::string vals[] = {nf_type_ == 0 ? "SMB  (Windows, NAS)" : "FTP", nf_addr_,
                                    nf_port_.empty() ? std::string(nf_type_ == 0 ? "445" : "21") + T("  (default)", "  (predefinita)") : nf_port_,
                                    nf_folder_, nf_user_, dots};
        float y = c.y + 110;
        for (int i = 0; i < 6; ++i)
        {
            const bool sel = i == netform_sel_;
            if (sel) list.rounded_rect({c.x + 20, y - 4, c.w - 40, 74}, 14, page_accent_.with_alpha(0.28f));
            ui::text(list, fonts.regular, labels[i], c.x + 44, y + 26, 19, kWhite.with_alpha(0.55f));
            const std::string v = i == 0 ? std::string("< ") + vals[i] + " >" : (vals[i].empty() ? std::string(T("(empty)", "(vuoto)")) : vals[i]);
            ui::text(list, fonts.semibold, v.c_str(), c.x + 44, y + 56, 24,
                     vals[i].empty() && i ? kWhite.with_alpha(0.35f) : kWhite);
            y += 84;
        }
        const bool save_sel = netform_sel_ == 6;
        const Rect b{c.x + 40, c.y + c.h - 110, c.w - 80, 64};
        list.rounded_rect(b, 32, save_sel ? page_accent_ : kWhite.with_alpha(0.12f));
        ui::text(list, fonts.semibold, T("Save", "Salva"), b.cx(), b.cy() + 9, 26, save_sel ? on_accent() : kWhite, gfx::Align::center);
        draw_hint_line(list, fonts.regular, T("Up/Down: field  \xC2\xB7  X: edit  \xC2\xB7  Left/Right: type  \xC2\xB7  O: cancel",
                                              "Su/Giu: campo  \xC2\xB7  X: modifica  \xC2\xB7  Sx/Dx: tipo  \xC2\xB7  O: annulla"),
                       c.cx(), c.y + c.h - 18, 18, kWhite.with_alpha(0.5f), gfx::Align::center);
    }
'''
s = rep(s, '    // ================= v8.50: SMB shares in the File manager =================', impl + '    // ================= v8.50: SMB shares in the File manager =================')
s = rep(s, '''        if (mlib_open_) { mlib_update(input, feedback); return; } // v8.25: movie library''',
        '''        if (mlib_open_) { mlib_update(input, feedback); return; } // v8.25: movie library
        if (netform_open_) { netform_update(input, feedback); return; } // v8.51: network-folder form''')
s = rep(s, '''        draw_tilemenu(frame.overlay);  // v8.47''', '''        draw_tilemenu(frame.overlay);  // v8.47
        draw_netform(frame.overlay);   // v8.51''')
s = s.replace('#include "ppcore/pp_smb.h" // v8.50', '#include "ppcore/pp_smb.h" // v8.50\n#include "ppcore/pp_ftp.h" // v8.51', 1)
assert 'pp_ftp.h' in s
save('src/concepts/psplay.cpp', s)
print('patch_v851_a_netform: ok')
