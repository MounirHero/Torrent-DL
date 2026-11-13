# v8.21 (a): photos - slideshow, On this day, screensaver, backup from the phone
#  - Photo viewer: Square starts/stops a slideshow (next photo every 5 s).
#  - Gallery: an "On this day" album first, with the photos taken on today's date in past years.
#  - Screensaver (Settings > Customization? no: Settings > System, setting 69, on by default):
#    after 5 minutes without input outside video, games and the photo viewer, your photos fill
#    the screen one after the other with the time; any button brings PS Play back.
#  - Phone page: new "Photos" tab - choose photos and videos on the phone and they are copied to
#    /data/ps_play/photos/phone (the Gallery shows them). Already sent files are skipped.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# --- slideshow in the photo viewer ---
s = rep(s, '''                // v8.06: foto precedente/successiva
                if (input.nav == Direction::left || input.nav == Direction::right)
                    photo_step(input.nav == Direction::right ? 1 : -1, feedback);
                break;''', '''                // v8.06: foto precedente/successiva
                if (input.nav == Direction::left || input.nav == Direction::right)
                {
                    photo_step(input.nav == Direction::right ? 1 : -1, feedback);
                    slideshow_t_ = 0; // v8.21: manual step restarts the timer
                }
                if (input.is_pressed(Action::west)) // v8.21: slideshow
                {
                    slideshow_ = !slideshow_;
                    slideshow_t_ = 0;
                    store_note_ = slideshow_ ? T("Slideshow: a photo every 5 seconds", "Presentazione: una foto ogni 5 secondi")
                                             : T("Slideshow stopped", "Presentazione ferma");
                    feedback.play(audio::Cue::toggle, 0.85f);
                }
                if (slideshow_ && (slideshow_t_ += 1.0 / 60.0) >= 5.0)
                {
                    slideshow_t_ = 0;
                    photo_step(1, feedback);
                }
                break;''')
s = rep(s, '''                     T("Left/Right: photo  \\xC2\\xB7  L2/R2: rotate  \\xC2\\xB7  O: back",
                       "Sx/Dx: foto  \\xC2\\xB7  L2/R2: ruota  \\xC2\\xB7  O: indietro"),''',
        '''                     T("Left/Right: photo  \\xC2\\xB7  Square: slideshow  \\xC2\\xB7  L2/R2: rotate  \\xC2\\xB7  O: back",
                       "Sx/Dx: foto  \\xC2\\xB7  Quadrato: presentazione  \\xC2\\xB7  L2/R2: ruota  \\xC2\\xB7  O: indietro"),''')

# --- On this day album ---
s = rep(s, '''        for (auto &album : albums_)
            std::sort(album.second.begin(), album.second.end());
        gallery_level_ = 0;''', '''        for (auto &album : albums_)
            std::sort(album.second.begin(), album.second.end());
        {
            // v8.21: "On this day" - photos taken on today's date in past years
            const std::time_t now = std::time(nullptr);
            std::tm today{};
            localtime_r(&now, &today);
            std::vector<std::string> otd;
            for (const auto &item : found)
            {
                struct stat st {};
                if (::stat(item.second.c_str(), &st) != 0) continue;
                std::tm t{};
                const std::time_t mt = st.st_mtime;
                localtime_r(&mt, &t);
                if (t.tm_mon == today.tm_mon && t.tm_mday == today.tm_mday && t.tm_year < today.tm_year)
                    otd.push_back(item.second);
            }
            if (!otd.empty())
                albums_.insert(albums_.begin(), {T("On this day", "In questo giorno"), otd});
        }
        gallery_level_ = 0;''')

# --- screensaver: setting 69 ---
s = rep(s, '''            {T("Your stats", "Le tue statistiche"), &tool_row_, 0, 0, kJbNames},                     // v8.16''',
        '''            {T("Your stats", "Le tue statistiche"), &tool_row_, 0, 0, kJbNames},                     // v8.16
            {T("Photo screensaver", "Salvaschermo con le foto"), &saver_on_, 0, 1, kOnOff},           // v8.21''')
s = rep(s, '''            {20, 49, 62, 68, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.16: + 68)''',
        '''            {20, 49, 62, 68, 57, 58, 59, 60, 61, 63, 21, 64, 65, 66, 67, 69, 54, 55, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.21: + 69)''')
s = rep(s, '''        Row rows[69]; // v8.10..v8.15 + v8.16: your stats''', '''        Row rows[70]; // v8.10..v8.16 + v8.21: photo screensaver''')
s = rep(s, '''        rows[68] = {T("Your stats", "Le tue statistiche"), ""}; // v8.16''', '''        rows[69] = {T("Photo screensaver", "Salvaschermo con le foto"), ""}; // v8.21
        std::snprintf(rows[69].value, 32, "%s", saver_on_ ? T("On", "Attivo") : T("Off", "Spento"));
        rows[68] = {T("Your stats", "Le tue statistiche"), ""}; // v8.16''')
s = rep(s, '''            if (settings_sel_ == 67) // v8.15: power saving''', '''            if (settings_sel_ == 69) // v8.21: photo screensaver
                if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/screensaver.txt"), "wb"))
                { std::fprintf(sf, "%d\\n", saver_on_); std::fclose(sf); }
            if (settings_sel_ == 67) // v8.15: power saving''')
s = rep(s, '''            if (FILE *pf = std::fopen(psplay::dp("/data/ps_play/config/power_save.txt"), "rb")) // v8.15''',
        '''            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/screensaver.txt"), "rb")) // v8.21
            { int sv = 1; if (std::fscanf(sf, "%d", &sv) == 1) saver_on_ = sv ? 1 : 0; std::fclose(sf); }
            if (FILE *pf = std::fopen(psplay::dp("/data/ps_play/config/power_save.txt"), "rb")) // v8.15''')
impl = r'''    // ================= v8.21: photo screensaver =================
    int saver_on_ = 1;
    bool slideshow_ = false;
    double slideshow_t_ = 0;
    std::mutex saver_mx_;
    std::vector<std::string> saver_photos_;
    std::atomic<int> saver_scan_{0}; // 0 not scanned, 1 scanning, 2 ready
    int saver_idx_ = 0;
    double saver_t_ = 0;
    bool saver_active() const
    {
        return saver_on_ && idle_t_ > 300.0 && page_ != Page::video && page_ != Page::emuplay && page_ != Page::player;
    }
    void saver_tick(double dt)
    {
        if (!saver_active()) { saver_t_ = 0; return; }
        if (saver_scan_.load() == 0 && saver_scan_.exchange(1) == 0)
            std::thread([this] {
                std::vector<std::pair<std::string, std::string>> found;
                static const char *kRoots[] = {"/data/ps_play", "/mnt/usb0", "/mnt/usb1"};
                for (const char *r : kRoots) scan_media_into(r, {"jpg", "jpeg", "png", "webp"}, found, 3);
                std::vector<std::string> v;
                for (const auto &f : found)
                    if (f.second.find("/cache/") == std::string::npos && f.second.find("/covers/") == std::string::npos &&
                        f.second.find("/backgrounds/") == std::string::npos)
                        v.push_back(f.second);
                // shuffle (simple LCG: <random> is not included in this file)
                unsigned seed = static_cast<unsigned>(std::time(nullptr));
                for (std::size_t i = v.size(); i > 1; --i)
                {
                    seed = seed * 1103515245u + 12345u;
                    std::swap(v[i - 1], v[(seed >> 8) % i]);
                }
                std::lock_guard<std::mutex> lk(saver_mx_);
                saver_photos_.swap(v);
                saver_scan_.store(2);
            }).detach();
        saver_t_ += dt;
        if (saver_t_ >= 8.0) { saver_t_ = 0; ++saver_idx_; }
    }
    void draw_saver(gfx::DrawList &list) const
    {
        if (!saver_active()) return;
        std::string cur, next;
        {
            std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(saver_mx_));
            if (saver_photos_.empty()) return;
            cur = saver_photos_[static_cast<std::size_t>(saver_idx_) % saver_photos_.size()];
            next = saver_photos_[static_cast<std::size_t>(saver_idx_ + 1) % saver_photos_.size()];
        }
        auto &cc = psplay::CoverCache::get();
        cc.request_hd(next); // ready before it is needed
        std::uint32_t t = cc.texture_hd_if_ready(cur);
        if (!t) { cc.request_hd(cur); t = cc.texture_if_ready(cur); if (!t) cc.texture(cur); }
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x000000));
        if (t)
        {
            const float fade = static_cast<float>(std::min(1.0, saver_t_ / 1.2));
            const float z = 1.0f + 0.04f * static_cast<float>(saver_t_ / 8.0); // slow zoom
            const float w = gfx::kVirtualWidth * z, h = gfx::kVirtualHeight * z;
            list.image(t, {(gfx::kVirtualWidth - w) * 0.5f, (gfx::kVirtualHeight - h) * 0.5f, w, h}, gfx::kFullUv,
                       kWhite.with_alpha(fade), 0.0f);
        }
        char hm[8];
        const std::time_t now = std::time(nullptr);
        std::tm lt{};
        localtime_r(&now, &lt);
        std::strftime(hm, sizeof(hm), "%H:%M", &lt);
        ui::text(list, context_.fonts.display, hm, 1830, 1010, 64, kWhite.with_alpha(0.85f), gfx::Align::right);
    }
'''
s = rep(s, '    // ================= v8.20: music =================', impl + '    // ================= v8.20: music =================')
s = rep(s, '''        lyrics_tick(dt);     // v8.20: synced lyrics''', '''        lyrics_tick(dt);     // v8.20: synced lyrics
        saver_tick(dt);      // v8.21: photo screensaver''')
s = rep(s, '''        if (sleep_dim_ > 0.01f) // v8.11: gentle sleep''', '''        draw_saver(frame.overlay); // v8.21: photo screensaver (above everything)
        if (sleep_dim_ > 0.01f) // v8.11: gentle sleep''')
# the button that wakes the screensaver only closes it (it must not act on the page below)
s = rep(s, '''        const InputFrame input = merge_pad(input_raw);
        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker''',
        '''        const InputFrame input = merge_pad(input_raw);
        diag_frame(input, dt, feedback); // v7.8: log, watchdog, root dati, marker
        if (saver_active() && (input.pressed || input.nav != Direction::none)) // v8.21: wake only
        {
            idle_t_ = 0;
            saver_t_ = 0;
            return;
        }''')
save('src/concepts/psplay.cpp', s)

# --- WebUI: photo upload + Photos tab on the phone page ---
w = load('src/ppcore/pp_webui.c')
w = rep(w, '''    if (strcmp(path, "/upload/bg") == 0 && (is_put || is_post)) {''', '''    if (strcmp(path, "/upload/photo") == 0 && (is_put || is_post)) { /* v8.21: photos from the phone */
        mkdir(PS_PLAY_DATA "/photos", 0777);
        handle_upload(fd, req, n, PS_PLAY_DATA "/photos/phone");
        goto cleanup;
    }

    if (strcmp(path, "/upload/bg") == 0 && (is_put || is_post)) {''')
w = rep(w, '''"<button data-t='n'>Now playing</button></header>"''', '''"<button data-t='n'>Now playing</button><button data-t='p'>Photos</button></header>"''')
w = rep(w, '''            "<div id='toast'></div><script>"''', '''            "<section id='p'><p class='dim'>Choose photos and videos: they are copied to the console "
            "(Gallery). Files already sent from this phone are skipped.</p>"
            "<input type='file' id='pf' multiple accept='image/*,video/*' style='width:100%;padding:16px;"
            "background:#141926;border-radius:12px;color:#e8eaf0'><button class='big' onclick='upPhotos()'>Copy to PS Play</button>"
            "<p id='pst' class='dim'></p></section>"
            "<div id='toast'></div><script>"''')
w = rep(w, '''            "poll();ev();setInterval(poll,2000);setInterval(ev,4000);"''', '''            "function upPhotos(){var fs=Array.prototype.slice.call($('#pf').files),sent={};"
            "try{sent=JSON.parse(localStorage.getItem('pp_sent')||'{}')}catch(e){}"
            "fs=fs.filter(function(f){return !sent[f.name+'|'+f.size]});var i=0,tot=fs.length;"
            "if(!tot){$('#pst').textContent='Nothing new to copy.';return}"
            "function nx(){if(i>=tot){$('#pst').textContent='Done: '+tot+' files copied.';toast('Photos copied');return}"
            "var f=fs[i],x=new XMLHttpRequest();x.open('POST','/upload/photo',true);x.setRequestHeader('X-Filename',f.name);"
            "x.upload.onprogress=function(e){if(e.lengthComputable)$('#pst').textContent=(i+1)+'/'+tot+'  '+f.name+'  '+Math.round(e.loaded*100/e.total)+'%'};"
            "x.onload=function(){sent[f.name+'|'+f.size]=1;localStorage.setItem('pp_sent',JSON.stringify(sent));i++;nx()};"
            "x.onerror=function(){$('#pst').textContent='Error on '+f.name};x.send(f)}nx()}"
            "poll();ev();setInterval(poll,2000);setInterval(ev,4000);"''')
save('src/ppcore/pp_webui.c', w)
print('patch_v821_a_photos: ok')
