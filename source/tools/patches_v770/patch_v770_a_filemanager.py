# v7.70 (a): File manager - icone, menu per tipo, file non supportati
#  - icone vettoriali per ogni riga: cartella, video, audio, immagine, testo, file gioco
#    (pkg, ffpkg, exfat, ffpfs, phu, lz4: pacchetto), archivio (libri colorati, stile WinRAR),
#    font, payload, playlist, sottotitoli, altro (con l'estensione)
#  - menu Options secondo il tipo:
#      file gioco  -> Installa (pkg), Sposta in usb0/, Sposta in data/homebrew/
#      archivio    -> Estrai qui, Estrai in una cartella (zip; rar/7z non ancora supportati)
#      video       -> Riproduci, Trasmetti (al renderer DLNA collegato)
#      audio       -> Riproduci
#      immagine    -> Visualizza, Imposta come sfondo
#      font        -> Imposta come font (salvato; applicazione in una versione futura)
#      payload     -> Invia a elfldr
#  - un file di formato non supportato non si apre piu' nel lettore video (e non finisce nella
#    cronologia come video): avviso e menu delle azioni
#  - tipi e voci del menu tradotti
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        kFmMkdir,
        kFmDelete,
    };''', '''        kFmMkdir,
        kFmDelete,
        // v7.70: azioni secondo il tipo di file
        kFmInstall,
        kFmMoveUsb,
        kFmMoveHomebrew,
        kFmSetFont,
        kFmExtractHere,
        kFmExtractDir,
        kFmPlay,
        kFmCast,
        kFmWallpaper,
        kFmSendPayload,
    };

    // v7.70: tipo di file, per icona, descrizione e menu
    enum class FType : std::uint8_t
    {
        folder, video, audio, image, text, game, archive, font, payload, playlist, subtitle, other
    };
    static FType fm_type(const std::string &name, bool dir)
    {
        if (dir)
            return FType::folder;
        if (has_ext(name, {"mp4", "mkv", "ts", "avi", "mov", "m4v", "mpg", "mpeg", "vob", "flv", "wmv", "webm",
                           "m2ts"}))
            return FType::video;
        if (has_ext(name, {"mp3", "flac", "ogg", "wav", "m4a", "aac", "opus", "wma"}))
            return FType::audio;
        if (has_ext(name, {"jpg", "jpeg", "png", "bmp", "gif", "webp"}))
            return FType::image;
        if (has_ext(name, {"pkg", "ffpkg", "exfat", "ffpfs", "phu", "lz4"}))
            return FType::game;
        if (has_ext(name, {"zip", "rar", "7z", "tar", "gz", "tgz", "bz2", "xz"}))
            return FType::archive;
        if (has_ext(name, {"ttf", "otf"}))
            return FType::font;
        if (has_ext(name, {"elf", "bin"}))
            return FType::payload;
        if (has_ext(name, {"m3u", "m3u8"}))
            return FType::playlist;
        if (has_ext(name, {"srt", "ass", "ssa", "vtt", "sub"}))
            return FType::subtitle;
        if (has_ext(name, {"json", "txt", "log", "ini", "cfg", "xml", "md", "csv", "nfo", "sh", "py", "conf"}))
            return FType::text;
        return FType::other;
    }
    static std::string fm_ext_upper(const std::string &name)
    {
        const std::size_t dot = name.rfind('.');
        if (dot == std::string::npos || dot + 1 >= name.size() || name.size() - dot > 6)
            return "";
        std::string ext = name.substr(dot + 1);
        for (char &c : ext)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return ext;
    }
    // icona vettoriale 40x40 centrata in (cx, cy)
    void draw_fm_icon(gfx::DrawList &list, const ui::Fonts &fonts, FType t, const std::string &name, float cx,
                      float cy) const
    {
        const float x = cx - 20.0f, y = cy - 20.0f;
        auto badge = [&](Color fill, const char *label) {
            list.rounded_rect({x, y, 40, 40}, 9, fill);
            if (label && *label)
                ui::text(list, fonts.semibold, label, cx, cy + 6.5f, std::strlen(label) > 3 ? 11.0f : 13.0f, kWhite,
                         gfx::Align::center);
        };
        switch (t)
        {
        case FType::folder:
            list.rounded_rect({x + 1, y + 6, 17, 8}, 3, Color::rgb(0xc98a12));
            list.rounded_rect({x + 1, y + 10, 38, 26}, 5, Color::rgb(0xf0b429));
            list.rounded_rect({x + 1, y + 10, 38, 5}, 2, Color::rgb(0xffd166, 0.65f));
            return;
        case FType::video:
        {
            list.rounded_rect({x, y, 40, 40}, 9, Color::rgb(0x2f6fdb));
            const float tri[6] = {cx - 6, cy - 9, cx - 6, cy + 9, cx + 10, cy};
            list.polygon(tri, 3, kWhite);
            return;
        }
        case FType::audio:
            list.rounded_rect({x, y, 40, 40}, 9, Color::rgb(0x8e44ad));
            list.circle(cx - 5, cy + 8, 5, kWhite);
            list.line(cx - 0.5f, cy + 8, cx - 0.5f, cy - 11, 2.5f, kWhite);
            list.line(cx - 0.5f, cy - 11, cx + 9, cy - 7, 2.5f, kWhite);
            return;
        case FType::image:
        {
            list.rounded_rect({x, y, 40, 40}, 9, Color::rgb(0x16a085));
            const float m[6] = {x + 6, y + 32, x + 18, y + 16, x + 30, y + 32};
            list.polygon(m, 3, kWhite.with_alpha(0.95f));
            const float m2[6] = {x + 20, y + 32, x + 28, y + 22, x + 35, y + 32};
            list.polygon(m2, 3, kWhite.with_alpha(0.75f));
            list.circle(x + 29, y + 12, 4, Color::rgb(0xffd166));
            return;
        }
        case FType::text:
        case FType::subtitle:
        case FType::playlist:
            list.rounded_rect({x + 5, y, 30, 40}, 5, Color::rgb(t == FType::text ? 0xdfe6f0 : 0xb8c4d6));
            for (int i = 0; i < 4; ++i)
                list.rounded_rect({x + 10, y + 9 + i * 7.0f, i == 3 ? 12.0f : 20.0f, 3}, 1.5f,
                                  Color::rgb(t == FType::playlist ? 0x5499c7 : 0x5d6d7e));
            return;
        case FType::game:
        {
            // pacchetto: scatola in prospettiva, colore PlayStation
            const float top[8] = {cx, y + 2, x + 38, y + 11, cx, y + 20, x + 2, y + 11};
            list.polygon(top, 4, Color::rgb(0x4d9bff));
            const float left[8] = {x + 2, y + 11, cx, y + 20, cx, y + 39, x + 2, y + 30};
            list.polygon(left, 4, Color::rgb(0x0070d1));
            const float right[8] = {cx, y + 20, x + 38, y + 11, x + 38, y + 30, cx, y + 39};
            list.polygon(right, 4, Color::rgb(0x00439c));
            const std::string e = fm_ext_upper(name);
            if (!e.empty())
                ui::text(list, fonts.semibold, e.c_str(), cx, y + 33, e.size() > 4 ? 8.0f : 9.5f, kWhite,
                         gfx::Align::center);
            return;
        }
        case FType::archive:
            // tre "libri" colorati legati da una cinghia, come l'icona classica di WinRAR
            list.rounded_rect({x + 2, y + 3, 36, 10}, 2, Color::rgb(0x8e44ad));
            list.rounded_rect({x + 2, y + 15, 36, 10}, 2, Color::rgb(0x27ae60));
            list.rounded_rect({x + 2, y + 27, 36, 10}, 2, Color::rgb(0xc0392b));
            list.rounded_rect({cx - 4, y + 1, 8, 38}, 2, Color::rgb(0x2c3e50));
            list.rounded_rect({cx - 2, y + 17, 4, 6}, 1, Color::rgb(0xf1c40f));
            return;
        case FType::font:
            badge(Color::rgb(0x34495e), nullptr);
            ui::text(list, fonts.display, "Aa", cx, cy + 7, 20, kWhite, gfx::Align::center);
            return;
        case FType::payload:
            badge(Color::rgb(0xc0392b), "ELF");
            return;
        case FType::other:
        default:
        {
            list.rounded_rect({x + 5, y, 30, 40}, 5, Color::rgb(0x7f8c9d));
            const std::string e = fm_ext_upper(name);
            if (!e.empty())
                ui::text(list, fonts.semibold, e.c_str(), cx, cy + 5, e.size() > 3 ? 9.0f : 11.0f, kWhite,
                         gfx::Align::center);
            return;
        }
        }
    }''')

# descrizione del tipo (tradotta)
a = s.index('    static std::string fm_kind(const std::string &name)\n')
b = s.index('    std::string fm_full(const FsEntry &e) const', a)
s = s[:a] + '''    std::string fm_kind(const std::string &name) const
    {
        switch (fm_type(name, false))
        {
        case FType::video: return T("Video", "Video");
        case FType::audio: return T("Audio", "Audio");
        case FType::image: return T("Image", "Immagine");
        case FType::text: return T("Text", "Testo");
        case FType::subtitle: return T("Subtitles", "Sottotitoli");
        case FType::game: return std::string(T("Game file", "File gioco")) + " " + fm_ext_upper(name);
        case FType::archive: return std::string(T("Archive", "Archivio")) + " " + fm_ext_upper(name);
        case FType::font: return T("Font", "Font");
        case FType::payload: return T("Payload (X: send)", "Payload (X: invia)");
        case FType::playlist: return T("Playlist (X: import into IPTV)", "Playlist (X: importa in IPTV)");
        default:
        {
            const std::string e = fm_ext_upper(name);
            return e.empty() ? std::string(T("File", "File")) : std::string(T("File", "File")) + " " + e;
        }
        }
    }

''' + s[b:]

# icona nella riga
s = rep(s, '''            const FsEntry &e = entries_[static_cast<std::size_t>(it.tag)];
            if (!draw_file_icon(canvas.list, e, row.x + 26, row.y + row.h * 0.5f))
                ui::text(canvas.list, canvas.fonts.semibold, e.is_dir ? "/" : "*", row.x + 26,
                         row.y + row.h * 0.5f + 9, 24, page_accent_, gfx::Align::center);''', '''            const FsEntry &e = entries_[static_cast<std::size_t>(it.tag)];
            // v7.70: icona vettoriale per ogni tipo (prima "/" o "*" per i tipi sconosciuti)
            draw_fm_icon(canvas.list, canvas.fonts, fm_type(e.name, e.is_dir), e.name, row.x + 26,
                         row.y + row.h * 0.5f);''')

# menu per tipo
s = rep(s, '''        add("Apri", kFmOpen, "X", !has);
        add(fm_marks_.empty() ? "Copia" : "Copia i marcati", kFmCopy, "Quadrato", !has);''', '''        add(T("Open", "Apri"), kFmOpen, "X", !has);
        if (has && fm_marks_.empty()) // v7.70: azioni secondo il tipo
        {
            const FsEntry &fe = entries_[static_cast<std::size_t>(files_sel_)];
            const FType ft = fm_type(fe.name, fe.is_dir);
            const bool zip = has_ext(fe.name, {"zip"});
            switch (ft)
            {
            case FType::game:
                if (has_ext(fe.name, {"pkg"}))
                    add(T("Install", "Installa"), kFmInstall);
                add(T("Move to usb0/", "Sposta in usb0/"), kFmMoveUsb);
                add(T("Move to data/homebrew/", "Sposta in data/homebrew/"), kFmMoveHomebrew);
                break;
            case FType::archive:
                add(zip ? T("Extract here", "Estrai qui") : T("Extract here (ZIP only for now)", "Estrai qui (per ora solo ZIP)"),
                    kFmExtractHere, "", !zip);
                add(T("Extract to a folder", "Estrai in una cartella"), kFmExtractDir, "", !zip);
                break;
            case FType::video:
                add(T("Play", "Riproduci"), kFmPlay);
                add(T("Cast (DLNA)", "Trasmetti (DLNA)"), kFmCast);
                break;
            case FType::audio:
                add(T("Play", "Riproduci"), kFmPlay);
                break;
            case FType::image:
                add(T("View", "Visualizza"), kFmPlay);
                add(T("Set as wallpaper", "Imposta come sfondo"), kFmWallpaper);
                break;
            case FType::font:
                add(T("Set as font", "Imposta come font"), kFmSetFont);
                break;
            case FType::payload:
                add(T("Send to elfldr", "Invia a elfldr"), kFmSendPayload);
                break;
            default:
                break;
            }
            sep();
        }
        add(fm_marks_.empty() ? T("Copy", "Copia") : T("Copy marked", "Copia i marcati"), kFmCopy, "Quadrato", !has);''')
s = rep(s, '''        add(fm_marks_.empty() ? "Taglia" : "Taglia i marcati", kFmCut, "", !has);''',
        '''        add(fm_marks_.empty() ? T("Cut", "Taglia") : T("Cut marked", "Taglia i marcati"), kFmCut, "", !has);''')
s = rep(s, '''        add(marked ? "Smarca" : "Marca", kFmMark, "L1", !has);''',
        '''        add(marked ? T("Unmark", "Smarca") : T("Mark", "Marca"), kFmMark, "L1", !has);''')
s = rep(s, '''        add("Rinomina", kFmRename, "", !has || !fm_marks_.empty());
        add("Nuova cartella", kFmMkdir);''', '''        add(T("Rename", "Rinomina"), kFmRename, "", !has || !fm_marks_.empty());
        add(T("New folder", "Nuova cartella"), kFmMkdir);''')
s = rep(s, '''        add(fm_marks_.empty() ? "Elimina" : "Elimina i marcati", kFmDelete, "Triangolo", !has, true);''',
        '''        add(fm_marks_.empty() ? T("Delete", "Elimina") : T("Delete marked", "Elimina i marcati"), kFmDelete,
            "Triangolo", !has, true);''')

# azioni
s = rep(s, '''            fm_dialog_.open(std::move(c), feedback);
            break;
        }
        default:
            break;
        }
        fm_update_info();
    }''', '''            fm_dialog_.open(std::move(c), feedback);
            break;
        }
        // ---- v7.70: azioni secondo il tipo
        case kFmPlay:
        case kFmSendPayload:
            fm_open(feedback); // stessa strada di Croce: riproduce, visualizza o invia
            break;
        case kFmInstall:
            if (!e)
                break;
            if (psplay::pkg_install_start(fm_full(*e).c_str()) == 0)
            {
                fm_flash_ = T("PKG install started (progress in PKG Install page)",
                              "Installazione PKG avviata (avanzamento nella pagina PKG Install)");
                feedback.play(audio::Cue::open, 0.9f);
            }
            else
            {
                fm_flash_ = T("Could not start the install", "Impossibile avviare l'installazione");
                feedback.play(audio::Cue::error, 0.9f, 0.0f, 0.7f);
            }
            break;
        case kFmMoveUsb:
        case kFmMoveHomebrew:
        {
            if (!e)
                break;
            std::string dir = tag == kFmMoveUsb ? std::string("/mnt/usb0") : std::string(psplay::dp("/data/homebrew"));
            struct stat ds {};
            if (tag == kFmMoveHomebrew)
                ::mkdir(dir.c_str(), 0777);
            if (::stat(dir.c_str(), &ds) != 0 || !S_ISDIR(ds.st_mode))
            {
                fm_flash_ = tag == kFmMoveUsb ? T("No USB drive in usb0", "Nessuna chiavetta in usb0")
                                              : T("Cannot create data/homebrew", "Impossibile creare data/homebrew");
                feedback.play(audio::Cue::error, 0.9f, 0.0f, 0.7f);
                break;
            }
            jobs_.add(psplay::Job::move, fm_full(*e), dir + "/" + e->name, std::string(T("Move ", "Sposta ")) + e->name);
            fm_flash_ = std::string(T("Moving to ", "Spostamento in ")) + dir + "/";
            feedback.play(audio::Cue::open, 0.9f);
            break;
        }
        case kFmExtractHere:
        case kFmExtractDir:
        {
            if (!e || !has_ext(e->name, {"zip"}))
                break;
            const std::string dest = tag == kFmExtractHere
                                         ? files_cwd_
                                         : files_cwd_ + "/" + e->name.substr(0, e->name.rfind('.'));
            jobs_.add(psplay::Job::extract_zip, fm_full(*e), dest, std::string(T("Extract ", "Estrai ")) + e->name);
            fm_flash_ = std::string(T("Extracting to ", "Estrazione in ")) + dest;
            feedback.play(audio::Cue::open, 0.9f);
            break;
        }
        case kFmCast:
            if (!e)
                break;
            if (dlna_avt_.empty())
            {
                fm_flash_ = T("Connect a DLNA renderer first (DLNA page)",
                              "Collega prima un renderer DLNA (pagina DLNA)");
                feedback.play(audio::Cue::error, 0.9f, 0.0f, 0.7f);
            }
            else
                dlna_play(feedback, download_url(fm_full(*e)));
            break;
        case kFmWallpaper:
            if (!e)
                break;
            wallpaper_path_ = fm_full(*e);
            if (FILE *w = std::fopen(psplay::dp("/data/ps_play/wallpaper.txt"), "wb"))
            {
                std::fputs(wallpaper_path_.c_str(), w);
                std::fclose(w);
            }
            fm_flash_ = T("Wallpaper set", "Sfondo impostato");
            feedback.play(audio::Cue::open, 0.9f);
            break;
        case kFmSetFont:
            if (!e)
                break;
            jobs_.add(psplay::Job::copy, fm_full(*e), psplay::data_root() + "/font_custom" + e->name.substr(e->name.rfind('.')),
                      "Font " + e->name);
            fm_flash_ = T("Font saved: it will be applied when runtime fonts are supported",
                          "Font salvato: verra' applicato quando i font a runtime saranno supportati");
            feedback.play(audio::Cue::open, 0.9f);
            break;
        default:
            break;
        }
        fm_update_info();
    }''')

# file non supportati: niente lettore video
s = rep(s, '''            else
            {
                media_path_ = files_cwd_ + "/" + e.name;
                media_name_ = e.name;
                media_size_ = e.size;
                play_time_ = 0.0f;
                playing_ = false;
                record_history(files_mode_ == FilesMode::audio   ? "audio"
                               : files_mode_ == FilesMode::photo ? "foto"
                                                                 : "video",
                               e.name, media_path_);''', '''            else if (const FType ft = fm_type(e.name, false); ft != FType::audio && ft != FType::image)
            {
                // v7.70: formato non supportato: prima finiva nel lettore video (e nella
                // cronologia come video). Ora avviso e menu delle azioni.
                fm_flash_ = std::string(T("No viewer for this format: ", "Nessun visualizzatore per questo formato: ")) +
                            fm_kind(e.name);
                feedback.play(audio::Cue::error, 0.7f, 0.0f, 0.8f);
                if (files_mode_ == FilesMode::all)
                    fm_open_menu(feedback);
            }
            else
            {
                media_path_ = files_cwd_ + "/" + e.name;
                media_name_ = e.name;
                media_size_ = e.size;
                play_time_ = 0.0f;
                playing_ = false;
                record_history(ft == FType::audio ? "audio" : "foto", e.name, media_path_);''')
save('src/concepts/psplay.cpp', s)
print('patch_v770_a_filemanager: ok')
