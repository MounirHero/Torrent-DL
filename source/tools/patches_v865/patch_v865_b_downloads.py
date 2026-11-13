# v8.65 (b): Download manager - three tabs with counts, In progress / Completed / Failed (L1/R1), the file-type
# icon of the file manager before each download, names shortened to their column, and rows no longer drawn over
# the phone-QR card on the right (they were 1750 px wide, the card starts at x 1430).
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
d0 = s.index('    void draw_downloads(gfx::DrawList &list) const')
a = s.index('        const auto items = downloader_.snapshot();', d0)
b = s.index('\n    }\n\n    void draw_torrent(gfx::DrawList &list) const', a)
s = s[:a] + r'''        const auto all = downloader_.snapshot(); // v8.65: tabs In progress / Completed / Failed
        auto tab_of = [](int st) { return st == 2 ? 1 : st == -1 ? 2 : 0; };
        int cnt[3] = {0, 0, 0};
        for (const auto &it : all) ++cnt[tab_of(it.state)];
        const char *tabs[3] = {T("In progress", "In corso"), T("Completed", "Completati"), T("Failed", "Falliti")};
        const Color tcol[3] = {page_accent_, Color::rgb(0x58d68d), Color::rgb(0xe74c3c)};
        float tx = kMargin - 10;
        for (int i = 0; i < 3; ++i)
        {
            const std::string lbl = std::string(tabs[i]) + "  " + std::to_string(cnt[i]);
            const bool on = i == dl_tab_;
            const float w = fonts.semibold.measure(lbl.c_str(), 22) + 44;
            const Rect tb{tx, 296, w, 48};
            list.rounded_rect(tb, 24, on ? tcol[i] : kWhite.with_alpha(0.07f));
            ui::text(list, fonts.semibold, lbl.c_str(), tb.cx(), tb.cy() + 8, 22, on ? on_accent() : kWhite.with_alpha(0.6f), gfx::Align::center);
            tx += w + 14;
        }
        ui::text(list, fonts.regular, "L1 / R1", tx + 8, 328, 18, kWhite.with_alpha(0.35f));
        auto items = all;
        items.clear();
        for (const auto &it : all) if (tab_of(it.state) == dl_tab_) items.push_back(it);
        if (items.empty())
        {
            ui::text(list, fonts.regular,
                     dl_tab_ == 0 ? T("Nothing downloading. Add downloads from the Payload Store, the Shop or the phone.",
                                      "Nessun download in corso. Aggiungili dal Payload Store, dallo Shop o dal telefono.")
                     : dl_tab_ == 1 ? T("No completed downloads yet.", "Ancora nessun download completato.")
                                    : T("No failed downloads.", "Nessun download fallito."),
                     kMargin, 400, 24, kWhite.with_alpha(0.5f));
            return;
        }
        float y = 366.0f;
        for (const auto &it : items)
        {
            const Rect row{kMargin - 10, y, 1360, 100};
            list.rounded_rect(row, 16, kWhite.with_alpha(0.06f));
            const Color state_col = it.state == 2 ? Color::rgb(0x58d68d) : it.state == -1 ? Color::rgb(0xe74c3c) : page_accent_;
            draw_fm_icon(list, fonts, fm_type(it.name, false), it.name, row.x + 40, row.y + 50); // same icons as the file manager
            const std::string nm = fonts.semibold.font ? fonts.semibold.font->fit(it.name, 24, 640) : it.name;
            ui::text(list, fonts.semibold, nm.c_str(), row.x + 80, row.y + 38, 24, kWhite);
            if (!it.info.empty())
            {
                const std::string inf = fonts.regular.font ? fonts.regular.font->fit(it.info, 19, 300) : it.info;
                ui::text(list, fonts.regular, inf.c_str(), row.x + 740, row.y + 38, 19, kWhite.with_alpha(0.55f));
            }
            const char *state = it.state == 0 ? T("queued", "in coda") : it.state == 3 ? T("checking link...", "controllo del link...")
                                : it.state == 1 ? T("downloading", "in download") : it.state == 2 ? T("completed", "completato") : it.error.c_str();
            ui::text(list, fonts.regular, state, row.x + row.w - 24, row.y + 38, 20, state_col, gfx::Align::right);
            const Rect bar{row.x + 80, row.y + 62, row.w - 104, 12};
            list.rounded_rect(bar, 6, kWhite.with_alpha(0.10f));
            float frac = it.total_bytes > 0 ? static_cast<float>(it.done_bytes) / static_cast<float>(it.total_bytes) : (it.state == 2 ? 1.0f : 0.0f);
            if (frac > 0.0f) list.rounded_rect({bar.x, bar.y, bar.w * tween::clamp01(frac), bar.h}, 6, state_col);
            char bytes[64];
            std::snprintf(bytes, sizeof(bytes), "%.1f / %.1f MB", static_cast<double>(it.done_bytes) / (1u << 20),
                          static_cast<double>(it.total_bytes) / (1u << 20));
            ui::text(list, fonts.regular, bytes, row.x + row.w - 24, row.y + 92, 17, kWhite.with_alpha(0.5f), gfx::Align::right);
            y += 112.0f;
            if (y > 960) break;
        }''' + s[b:]
m = re.search(r'    void update_dl_page\(const InputFrame &input, app::Feedback &feedback\)\n    \{\n', s)
assert m, 'update_dl_page'
s = s[:m.end()] + '''        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next)) // v8.65: tabs
        {
            dl_tab_ = (dl_tab_ + (input.is_pressed(Action::page_next) ? 1 : 2)) % 3;
            feedback.play(audio::Cue::tab, 0.9f);
        }
''' + s[m.end():]
s = s.replace('    // ================= v8.64: IPTV - choose the active list =================', '''    int dl_tab_ = 0; // v8.65: download manager tab (0 in progress, 1 completed, 2 failed)
    // ================= v8.64: IPTV - choose the active list =================''', 1)
assert 'int dl_tab_ = 0;' in s
save('src/concepts/psplay.cpp', s)
print('patch_v865_b_downloads: ok')
