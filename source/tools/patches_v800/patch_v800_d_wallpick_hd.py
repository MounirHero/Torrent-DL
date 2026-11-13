# v8.00 (d): wallpaper picker come dialog con anteprime HD + qualita' originale
# Sostituisce il ciclo L/R con un dialog a griglia che mostra anteprime HD delle immagini
# trovate su USB e /data. X applica la scelta a qualita' originale. Le cartelle interne
# (cache, asset) sono escluse come dalla v7.99.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# aggiungi stato del picker (dopo wall_mode_)
s = rep(s, '    int wall_mode_ = 1; // v7.94: 0 off, 1 semitrasparente, 2 pieno',
        '''    int wall_mode_ = 1; // v7.94: 0 off, 1 semitrasparente, 2 pieno
    // v8.00: picker dialog
    bool wallpick_open_ = false;
    int wallpick_sel_ = 0, wallpick_top_ = 0;
    std::vector<std::string> wall_list_;''')
# sostituisci wallpaper_cycle con wallpick_show nel settings
s = rep(s, '''            else if (settings_sel_ == 31)
                wallpaper_cycle(feedback);''',
        '''            else if (settings_sel_ == 31)
                wallpick_open(feedback);''')
# aggiungi le funzioni prima di wallpaper_cycle
s = rep(s, '    void wallpaper_cycle(app::Feedback &feedback)',
        '''    void wallpick_open(app::Feedback &feedback)
    {
        wall_list_.clear();
        std::vector<std::pair<std::string,std::string>> found;
        static const char *kRoots[] = {"/mnt/usb0","/mnt/usb1","/mnt/usb2","/mnt/usb3"};
        for (const char *r : kRoots) scan_media_into(r,{"jpg","jpeg","png","webp"},found,2);
        scan_media_into(psplay::data_root().c_str(),{"jpg","jpeg","png","webp"},found,1);
        for (const auto &it : found) wall_list_.push_back(it.second);
        std::sort(wall_list_.begin(), wall_list_.end());
        wallpick_open_ = true;
        wallpick_sel_ = 0; wallpick_top_ = 0;
        feedback.play(audio::Cue::modal_open, 0.85f);
    }
    void wallpick_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (!wallpick_open_) return;
        const int n = static_cast<int>(wall_list_.size()) + 1;
        const int cols = 4, rows_vis = 3;
        if (input.nav == Direction::right && wallpick_sel_ < n-1) { ++wallpick_sel_; feedback.play(audio::Cue::focus,0.8f); }
        if (input.nav == Direction::left  && wallpick_sel_ > 0)   { --wallpick_sel_; feedback.play(audio::Cue::focus,0.8f); }
        if (input.nav == Direction::down  && wallpick_sel_+cols < n) { wallpick_sel_+=cols; feedback.play(audio::Cue::focus,0.8f); }
        if (input.nav == Direction::up    && wallpick_sel_-cols >= 0) { wallpick_sel_-=cols; feedback.play(audio::Cue::focus,0.8f); }
        const int row = wallpick_sel_/cols;
        if (row < wallpick_top_) wallpick_top_ = row;
        else if (row >= wallpick_top_+rows_vis) wallpick_top_ = row-rows_vis+1;
        if (input.is_pressed(Action::confirm))
        {
            wallpaper_path_ = wallpick_sel_==0 ? std::string()
                            : wall_list_[static_cast<std::size_t>(wallpick_sel_-1)];
            if (FILE *f=std::fopen(psplay::dp("/data/ps_play/wallpaper.txt"),"wb"))
            { std::fprintf(f,"%s\\n",wallpaper_path_.c_str()); std::fclose(f); }
            store_note_ = wallpaper_path_.empty() ? T("Wallpaper: off","Sfondo: nessuno")
                                                  : T("Wallpaper set","Sfondo impostato");
            wallpick_open_ = false;
            feedback.play(audio::Cue::open, 0.9f);
        }
        if (input.is_pressed(Action::back))
        { wallpick_open_=false; page_ate_back_=true; feedback.play(audio::Cue::modal_close,0.8f); }
    }
    void wallpick_draw(app::Frame &frame) const
    {
        if (!wallpick_open_) return;
        gfx::DrawList &list = frame.overlay;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0,0,1920,1080},0,Color::rgb(0x02040a,0.88f));
        ui::text(list,fonts.display,T("Choose wallpaper","Scegli lo sfondo"),120,108,46,kWhite);
        ui::text(list,fonts.regular,T("Cross: apply  \\xC2\\xB7  Circle: close","Croce: applica  \\xC2\\xB7  Cerchio: chiudi"),
                 120,162,20,kWhite.with_alpha(0.5f));
        const int n=static_cast<int>(wall_list_.size())+1, cols=4;
        const float cw=412,ch=232,gx=26,gy=22,x0=120,y0=210;
        auto &cc=psplay::CoverCache::get();
        for (int i=0;i<n;++i)
        {
            const int r=i/cols,c=i%cols;
            if (r<wallpick_top_||r>=wallpick_top_+3) continue;
            const Rect cell{x0+c*(cw+gx),y0+(r-wallpick_top_)*(ch+gy),cw,ch};
            const bool sel=i==wallpick_sel_;
            if (i==0)
            {
                list.rounded_rect(cell,14,gfx::mix(Color::rgb(0x11162a),page_accent_,0.3f));
                ui::text(list,fonts.semibold,T("None (animated)","Nessuno (animato)"),
                         cell.cx(),cell.cy()+8,24,kWhite.with_alpha(0.8f),gfx::Align::center);
            }
            else
            {
                const std::string &p=wall_list_[static_cast<std::size_t>(i-1)];
                std::uint32_t t=cc.texture_hd_if_ready(p);
                if (!t) { t=cc.texture_if_ready(p); cc.request_hd(p); }
                if (!t) { cc.texture(p); list.rounded_rect(cell,14,kWhite.with_alpha(0.06f)); }
                else list.image(t,cell,gfx::kFullUv,kWhite,14.0f);
                if (sel && p==wallpaper_path_)
                {
                    list.rounded_rect({cell.x+cell.w-36,cell.y+8,28,28},14,page_accent_);
                    ui::text(list,fonts.semibold,"\\xE2\\x9C\\x93",cell.x+cell.w-22,cell.y+24,16,
                             Color::rgb(0x0b0d16),gfx::Align::center);
                }
            }
            if (sel) list.bordered_rect(cell.inset(-4),16,Color::rgb(0x000000,0.0f),4.0f,kWhite);
        }
        if (wallpick_sel_>0&&wallpick_sel_<=static_cast<int>(wall_list_.size()))
        {
            const std::string &cp=wall_list_[static_cast<std::size_t>(wallpick_sel_-1)];
            const std::string fn=cp.substr(cp.rfind('/')+1);
            ui::text(list,fonts.regular,fn.c_str(),960,1048,19,kWhite.with_alpha(0.6f),gfx::Align::center);
        }
    }
    void wallpaper_cycle(app::Feedback &feedback)''')
# aggiorna nel settings la descrizione del bottone
s = rep(s, '{T("Wallpaper", "Sfondo home"), &wall_row_, 0, 1, kJbNames},',
        '{T("Wallpaper", "Sfondo home"), &wall_row_, 0, 0, kJbNames}, // v8.00: apre picker (non ciclabile)')
# chiama wallpick_update dalla update_settings e wallpick_draw dal draw
s = rep(s, '    void update_settings(const InputFrame &input, app::Feedback &feedback)',
        '''    void update_wallpick_wrap(const InputFrame &input, app::Feedback &feedback)
    {
        if (wallpick_open_) { wallpick_update(input, feedback); }
    }
    void update_settings(const InputFrame &input, app::Feedback &feedback)''')
# inietta update e draw nel posto giusto
s = rep(s, '    void draw_settings(gfx::DrawList &list) const',
        '''    void draw_wallpick_wrap(app::Frame &frame) const { wallpick_draw(frame); }
    void draw_settings(gfx::DrawList &list) const''')
save('src/concepts/psplay.cpp', s)
print('patch_v800_d_wallpick_hd: ok')
