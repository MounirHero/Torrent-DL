# v7.41: emulatori - configurazione dei comandi per sistema, levetta analogica
#  - Options nella pagina emulatori (scheda di un sistema o lista dei giochi): pannello dei
#    comandi del sistema; per ogni funzione (es. NES: A, B, Turbo, Select, Start) si sceglie il
#    tasto PS5 (Sx/Dx), Quadrato ripristina i predefiniti, Cerchio salva ed esce.
#    Salvati in /data/ps_play/emu_controls.txt. Frecce, levetta e L3+R3 (esci) restano fissi.
#    La riassegnazione avviene prima del core: il core riceve i tasti che si aspetta.
#  - la levetta sinistra arriva al core (prima sempre al centro: nessun movimento analogico)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# sistema in uso al lancio
s = rep(s, '''            emu_rom_path_ = rom;''', '''            emu_rom_path_ = rom;
            emu_sysdir_ = em.dir.substr(em.dir.rfind('/') + 1); // v7.41: comandi del sistema''')
# applicazione della mappa e levetta
s = rep(s, '''        if (input.is_held(Action::l3)) b |= 0x0002;
        if (input.is_held(Action::r3)) b |= 0x0004;
        emu_handle_ps5_pad(b, 128, 128, 128, 128);''', '''        if (input.is_held(Action::l3)) b |= 0x0002;
        if (input.is_held(Action::r3)) b |= 0x0004;
        b = emu_map_buttons(emu_sysdir_, b); // v7.41: comandi riassegnati
        const int lx = std::clamp(128 + static_cast<int>(input.stick_x * 127.0f), 0, 255);
        const int ly = std::clamp(128 + static_cast<int>(input.stick_y * 127.0f), 0, 255);
        emu_handle_ps5_pad(b, lx, ly, 128, 128); // v7.41: levetta sinistra al core''')
# apertura del pannello (Options) e sua gestione
s = rep(s, '''        case Page::emulators:
            if (hh_open_) // v7.40: Shop homebrew
            {''', '''        case Page::emulators:
            if (ec_open_) // v7.41: comandi
            {
                ec_update(input, feedback);
                break;
            }
            if (input.is_pressed(Action::menu) && !emus_.empty() && !hh_open_)
            {
                const Emu &em = emus_[static_cast<std::size_t>(std::clamp(grid_sel_, 0, static_cast<int>(emus_.size()) - 1))];
                const std::string sd = em.dir.substr(em.dir.rfind('/') + 1);
                if (!ec_funcs(sd).empty())
                {
                    ec_sys_ = sd;
                    ec_name_ = em.name;
                    ec_sel_ = 0;
                    ec_open_ = true;
                    feedback.play(audio::Cue::modal_open, 0.8f);
                }
                break;
            }
            if (hh_open_) // v7.40: Shop homebrew
            {''')
s = rep(s, '''                draw_hh(list); // v7.40''', '''                draw_hh(list); // v7.40
                draw_ec(list); // v7.41''')
# funzioni
s = rep(s, '''    // ---------------- v7.40: Shop homebrew (Homebrew Hub) ----------------''', '''    // ---------------- v7.41: comandi degli emulatori ----------------
    struct EcFunc
    {
        const char *label;
        std::uint32_t def; // tasto PS5 predefinito (bit come in update_emuplay)
    };
    static const std::vector<EcFunc> &ec_funcs(const std::string &sd)
    {
        static const std::vector<EcFunc> kGb{{"A", 0x2000}, {"B", 0x4000}, {"Start", 0x0008}, {"Select", 0x1000}};
        static const std::vector<EcFunc> kMd{{"A", 0x8000}, {"B", 0x4000}, {"C", 0x2000}, {"Start", 0x0008}};
        static const std::vector<EcFunc> kPs1{{"Cross", 0x4000}, {"Circle", 0x2000}, {"Square", 0x8000},
                                              {"Triangle", 0x1000}, {"L1", 0x0400}, {"R1", 0x0800},
                                              {"L2", 0x0100}, {"R2", 0x0200}, {"Start", 0x0008}};
        static const std::vector<EcFunc> kLr{{"A", 0x2000}, {"B", 0x4000}, {"Turbo / Y", 0x8000},
                                             {"Select", 0x1000}, {"Start", 0x0008}};
        static const std::vector<EcFunc> kNone;
        if (sd == "gb") return kGb;
        if (sd == "md") return kMd;
        if (sd == "psx") return kPs1;
        if (sd == "nes" || sd == "sms" || sd == "gg" || sd == "a7800") return kLr;
        return kNone;
    }
    static const std::uint32_t *ec_choice_bits(int &n)
    {
        static const std::uint32_t kBits[] = {0x4000, 0x2000, 0x8000, 0x1000, 0x0400, 0x0800, 0x0100, 0x0200, 0x0008};
        n = 9;
        return kBits;
    }
    static const char *ec_choice_name(std::uint32_t bit)
    {
        switch (bit)
        {
        case 0x4000: return "Cross";
        case 0x2000: return "Circle";
        case 0x8000: return "Square";
        case 0x1000: return "Triangle";
        case 0x0400: return "L1";
        case 0x0800: return "R1";
        case 0x0100: return "L2";
        case 0x0200: return "R2";
        case 0x0008: return "Options";
        default: return "-";
        }
    }
    // tasto PS5 assegnato alla funzione i del sistema sd
    std::uint32_t ec_get(const std::string &sd, std::size_t i) const
    {
        const auto it = ec_map_.find(sd);
        if (it != ec_map_.end() && i < it->second.size() && it->second[i])
            return it->second[i];
        const auto &f = ec_funcs(sd);
        return i < f.size() ? f[i].def : 0;
    }
    // tasti premuti -> tasti attesi dal core (frecce, L3, R3 invariati)
    std::uint32_t emu_map_buttons(const std::string &sd, std::uint32_t in) const
    {
        const auto &f = ec_funcs(sd);
        if (f.empty() || ec_map_.find(sd) == ec_map_.end())
            return in;
        std::uint32_t out = in & (0x0010 | 0x0020 | 0x0040 | 0x0080 | 0x0002 | 0x0004);
        for (std::size_t i = 0; i < f.size(); ++i)
            if (in & ec_get(sd, i))
                out |= f[i].def;
        return out;
    }
    void ec_load()
    {
        if (FILE *fp = std::fopen(psplay::dp("/data/ps_play/emu_controls.txt"), "rb"))
        {
            char line[256];
            while (std::fgets(line, sizeof(line), fp))
            {
                char sd[16] = {0};
                int off = 0;
                if (std::sscanf(line, "%15s%n", sd, &off) != 1)
                    continue;
                std::vector<std::uint32_t> v;
                unsigned x = 0;
                int used = 0;
                const char *p = line + off;
                while (std::sscanf(p, "%x%n", &x, &used) == 1)
                {
                    v.push_back(x);
                    p += used;
                }
                ec_map_[sd] = v;
            }
            std::fclose(fp);
        }
    }
    void ec_save() const
    {
        if (FILE *fp = std::fopen(psplay::dp("/data/ps_play/emu_controls.txt"), "wb"))
        {
            for (const auto &kv : ec_map_)
            {
                std::fprintf(fp, "%s", kv.first.c_str());
                for (std::uint32_t b : kv.second)
                    std::fprintf(fp, " %x", b);
                std::fprintf(fp, "\\n");
            }
            std::fclose(fp);
        }
    }
    void ec_update(const InputFrame &input, app::Feedback &feedback)
    {
        const auto &f = ec_funcs(ec_sys_);
        auto &m = ec_map_[ec_sys_];
        if (m.size() < f.size())
            for (std::size_t i = m.size(); i < f.size(); ++i)
                m.push_back(f[i].def);
        page_ate_back_ = input.is_pressed(Action::back);
        if (input.is_pressed(Action::back))
        {
            ec_open_ = false;
            ec_save();
            store_note_ = T("Controls saved", "Comandi salvati");
            feedback.play(audio::Cue::modal_close, 0.8f);
            return;
        }
        if (input.is_pressed(Action::west))
        {
            for (std::size_t i = 0; i < f.size(); ++i)
                m[i] = f[i].def;
            feedback.play(audio::Cue::toggle, 0.8f);
        }
        if (input.nav == Direction::up && ec_sel_ > 0)
            --ec_sel_;
        if (input.nav == Direction::down && ec_sel_ + 1 < static_cast<int>(f.size()))
            ++ec_sel_;
        if (input.nav == Direction::left || input.nav == Direction::right)
        {
            int n = 0;
            const std::uint32_t *bits = ec_choice_bits(n);
            int cur = 0;
            for (int k = 0; k < n; ++k)
                if (bits[k] == m[static_cast<std::size_t>(ec_sel_)])
                    cur = k;
            cur = (cur + (input.nav == Direction::right ? 1 : n - 1)) % n;
            m[static_cast<std::size_t>(ec_sel_)] = bits[cur];
            feedback.play(audio::Cue::focus, 0.8f);
        }
    }
    void draw_ec(gfx::DrawList &list) const
    {
        if (!ec_open_)
            return;
        const ui::Fonts &fonts = context_.fonts;
        const auto &f = ec_funcs(ec_sys_);
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x05070f, 0.85f));
        const Rect panel{560, 160, 800, 140 + 64.0f * f.size() + 90};
        list.rounded_rect(panel, 22, Color::rgb(0x0b0e17, 0.97f));
        list.bordered_rect(panel, 22, Color::rgb(0x000000, 0.0f), 1.5f, page_accent_.with_alpha(0.4f));
        const std::string title = std::string(T("Controls \\xC2\\xB7 ", "Comandi \\xC2\\xB7 ")) + ec_name_;
        ui::text(list, fonts.display, title.c_str(), panel.x + 40, panel.y + 66, 36, kWhite);
        ui::text(list, fonts.regular, T("Function of the console  \\xE2\\x86\\x92  PS5 button", "Funzione della console  \\xE2\\x86\\x92  tasto PS5"),
                 panel.x + 40, panel.y + 104, 18, kWhite.with_alpha(0.5f));
        for (std::size_t i = 0; i < f.size(); ++i)
        {
            const Rect row{panel.x + 30, panel.y + 128 + 64.0f * i, panel.w - 60, 54};
            const bool sel = static_cast<int>(i) == ec_sel_;
            list.rounded_rect(row, 12, sel ? page_accent_.with_alpha(0.2f) : kWhite.with_alpha(0.04f));
            if (sel)
                list.bordered_rect(row, 12, Color::rgb(0x000000, 0.0f), 2, page_accent_);
            ui::text(list, fonts.semibold, f[i].label, row.x + 24, row.cy() + 8, 22, kWhite);
            const std::uint32_t b = ec_get(ec_sys_, i);
            const std::string v = std::string(sel ? "\\xE2\\x97\\x80  " : "") + ec_choice_name(b) + (sel ? "  \\xE2\\x96\\xB6" : "") +
                                  (b != f[i].def ? "  *" : "");
            ui::text(list, fonts.semibold, v.c_str(), row.x + row.w - 24, row.cy() + 8, 22, sel ? page_accent_ : kWhite.with_alpha(0.8f),
                     gfx::Align::right);
        }
        ui::text(list, fonts.regular,
                 T("Up/Down: function \\xC2\\xB7 Left/Right: button \\xC2\\xB7 Square: defaults \\xC2\\xB7 Circle: save \\xC2\\xB7 D-pad, left stick and L3+R3 (exit) are fixed",
                   "Su/Gi\\xC3\\xB9: funzione \\xC2\\xB7 Sx/Dx: tasto \\xC2\\xB7 Quadrato: predefiniti \\xC2\\xB7 Cerchio: salva \\xC2\\xB7 frecce, levetta e L3+R3 (esci) fissi"),
                 panel.cx(), panel.y + panel.h - 34, 17, kWhite.with_alpha(0.55f), gfx::Align::center);
    }

    // ---------------- v7.40: Shop homebrew (Homebrew Hub) ----------------''')
# stato e caricamento
s = rep(s, '''    // v7.40: Shop homebrew
    psplay::hhub::Catalog hhub_;''', '''    // v7.41: comandi degli emulatori
    std::map<std::string, std::vector<std::uint32_t>> ec_map_;
    std::string emu_sysdir_, ec_sys_, ec_name_;
    bool ec_open_ = false;
    int ec_sel_ = 0;
    // v7.40: Shop homebrew
    psplay::hhub::Catalog hhub_;''')
s = rep(s, '''        dl_parallel_apply(false);''', '''        dl_parallel_apply(false);
        ec_load(); // v7.41''')
s = rep(s, '''        if (page_ == Page::emulators && emu_level_ == 0 && !hh_open_) // v7.40
            add(B::square, T("Homebrew Shop", "Shop homebrew"));''', '''        if (page_ == Page::emulators && emu_level_ == 0 && !hh_open_ && !ec_open_) // v7.40
            add(B::square, T("Homebrew Shop", "Shop homebrew"));
        if (page_ == Page::emulators && !hh_open_ && !ec_open_) // v7.41
            add(B::options, T("Controls", "Comandi"));''')
if '#include <map>' not in s:
    s = s.replace('#include <algorithm>', '#include <algorithm>\n#include <map>', 1)
save('src/concepts/psplay.cpp', s)
print('patch_v741_b_emu_controls: ok')
