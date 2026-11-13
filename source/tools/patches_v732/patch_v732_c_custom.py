# v7.32: Personalizzazione, colore unico dei tile, tema icone, pulsanti di aiuto tradotti,
# marchio in basso a destra
#  - nuova sezione Impostazioni "PERSONALIZZAZIONE": tema icone (originali, bianche, colore
#    accento o uno dei 15 colori), colore dei tile (uniforme / per sezione), colore accento,
#    font, angoli dei tile, dimensione icone, sfondo dei tile; salvata in /data/ps_play/custom.txt
#  - tile: stesso colore per tutti (accento scelto, o verde dell'app con accento Auto), tranne
#    giochi e Shop
#  - pulsanti di aiuto in basso: dizionario in 5 lingue (inglese, italiano, spagnolo, francese,
#    tedesco) secondo la lingua delle Impostazioni (prima solo italiano). I font contengono solo
#    caratteri ASCII: spagnolo/francese/tedesco senza accenti
#  - home: tolti QR, "WEB CONTROL PANEL" e indirizzo dall'angolo in basso a destra; logo,
#    "By InsideMatrixDev" e link ko-fi spostati li' (prima in alto a destra)
#  - Servizi: separatore del percorso "›" (non presente nei font) sostituito da "→"
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

HINTS = [  # italiano, inglese, spagnolo, francese, tedesco (solo ASCII: i font non hanno accenti)
 ("Aggiorna guida", "Refresh guide", "Actualizar guia", "Actualiser le guide", "Programm aktualisieren"),
 ("Aggiungi catalogo", "Add catalog", "Anadir catalogo", "Ajouter un catalogue", "Katalog hinzufuegen"),
 ("Annulla", "Cancel", "Cancelar", "Annuler", "Abbrechen"),
 ("Annulla / togli", "Cancel / remove", "Cancelar / quitar", "Annuler / retirer", "Abbrechen / entfernen"),
 ("Anteprima", "Preview", "Vista previa", "Apercu", "Vorschau"),
 ("Apri", "Open", "Abrir", "Ouvrir", "Oeffnen"),
 ("Apri catalogo", "Open catalog", "Abrir catalogo", "Ouvrir le catalogue", "Katalog oeffnen"),
 ("Ascolta", "Listen", "Escuchar", "Ecouter", "Anhoeren"),
 ("Azioni", "Actions", "Acciones", "Actions", "Aktionen"),
 ("Brano", "Track", "Pista", "Piste", "Titel"),
 ("Cambia canale", "Change channel", "Cambiar canal", "Changer de chaine", "Sender wechseln"),
 ("Canali", "Channels", "Canales", "Chaines", "Sender"),
 ("Catalogo", "Catalog", "Catalogo", "Catalogue", "Katalog"),
 ("Cerca", "Search", "Buscar", "Rechercher", "Suchen"),
 ("Chiudi", "Close", "Cerrar", "Fermer", "Schliessen"),
 ("Conferma", "Confirm", "Confirmar", "Confirmer", "Bestaetigen"),
 ("Connetti", "Connect", "Conectar", "Connecter", "Verbinden"),
 ("Copia", "Copy", "Copiar", "Copier", "Kopieren"),
 ("Dettagli", "Details", "Detalles", "Details", "Details"),
 ("Elimina", "Delete", "Eliminar", "Supprimer", "Loeschen"),
 ("Ferma", "Stop", "Detener", "Arreter", "Stopp"),
 ("Ferma anteprima", "Stop preview", "Detener vista previa", "Arreter l'apercu", "Vorschau stoppen"),
 ("Guarda", "Watch", "Ver", "Regarder", "Ansehen"),
 ("Incolla magnet", "Paste magnet", "Pegar magnet", "Coller un magnet", "Magnet einfuegen"),
 ("Indietro", "Back", "Atras", "Retour", "Zurueck"),
 ("Installa", "Install", "Instalar", "Installer", "Installieren"),
 ("Marca", "Mark", "Marcar", "Marquer", "Markieren"),
 ("Notifiche", "Notifications", "Notificaciones", "Notifications", "Mitteilungen"),
 ("Pausa", "Pause", "Pausa", "Pause", "Pause"),
 ("Pausa / riprendi", "Pause / resume", "Pausa / reanudar", "Pause / reprendre", "Pause / fortsetzen"),
 ("Playlist", "Playlist", "Lista", "Playlist", "Playlist"),
 ("Pulisci terminati", "Clear finished", "Limpiar terminados", "Effacer termines", "Fertige entfernen"),
 ("Riprendi", "Resume", "Reanudar", "Reprendre", "Fortsetzen"),
 ("Riscansiona", "Rescan", "Volver a buscar", "Reanalyser", "Neu scannen"),
 ("Scansione", "Scan", "Escanear", "Analyser", "Scannen"),
 ("Scarica", "Download", "Descargar", "Telecharger", "Herunterladen"),
 ("Scarica da link", "Download from link", "Descargar de enlace", "Telecharger un lien", "Von Link laden"),
 ("Scegli", "Choose", "Elegir", "Choisir", "Waehlen"),
 ("Scegli e cambia", "Choose & change", "Elegir y cambiar", "Choisir et modifier", "Waehlen & aendern"),
 ("Schermo intero", "Full screen", "Pantalla completa", "Plein ecran", "Vollbild"),
 ("Sfoglia", "Browse", "Explorar", "Parcourir", "Durchsuchen"),
 ("Su", "Up", "Subir", "Remonter", "Nach oben"),
 ("Tab e riquadri", "Tabs & tiles", "Pestanas y mosaicos", "Onglets et tuiles", "Tabs & Kacheln"),
 ("Togli completati", "Remove completed", "Quitar completados", "Retirer termines", "Fertige entfernen"),
 ("Tutti i titoli", "All titles", "Todos los titulos", "Tous les titres", "Alle Titel"),
 ("Verifica aggiornamenti", "Check for updates", "Buscar actualizaciones", "Verifier les mises a jour", "Nach Updates suchen"),
 ("Verifica connessione", "Test connection", "Probar conexion", "Tester la connexion", "Verbindung testen"),
]
def cstr(x): return '"' + x.replace('\\', '\\\\').replace('"', '\\"') + '"'
table = ',\n'.join('            {%s}' % ', '.join(cstr(v) for v in row) for row in HINTS)

s = load('src/concepts/psplay.cpp')

# ---------------------------------------------------------------- colore dei tile
for old in ('accent_or(focused_tile().accent)',):
    assert s.count(old) == 3, s.count(old)
    s = s.replace(old, 'tile_color(focused_tile())')
s = rep(s, 'accent_or(page_ == Page::home ? focused_tile().accent : page_accent_)',
        '(page_ == Page::home ? tile_color(focused_tile()) : accent_or(page_accent_))')
assert s.count('accent_or(tile.accent)') == 2
s = s.replace('accent_or(tile.accent)', 'tile_color(tile)')

# ---------------------------------------------------------------- tile: angoli, sfondo, icone
s = rep(s, '''            const float radius = focused ? 14.0f : 12.0f;''',
        '''            const float base_r = cust_corner_ == 1 ? 4.0f : cust_corner_ == 2 ? 26.0f : 12.0f; // v7.32
            const float radius = focused ? base_r + 2.0f : base_r;''')
s = rep(s, '''            list.rounded_rect(r, radius, Color::rgb(0x000000, focused ? 1.0f : 0.8f));''',
        '''            if (cust_tilebg_ == 1) // v7.32: vetro
                list.rounded_rect(r, radius, Color::rgb(0x0b0e17, focused ? 0.75f : 0.5f));
            else if (cust_tilebg_ == 2) // colorato
                list.rounded_rect(r, radius, gfx::mix(Color::rgb(0x000000), selc, focused ? 0.22f : 0.14f));
            else
                list.rounded_rect(r, radius, Color::rgb(0x000000, focused ? 1.0f : 0.8f));''')
s = rep(s, '''            const float isz = focused ? 108.0f : 72.0f;''',
        '''            const float isz = (focused ? 108.0f : 72.0f) * (cust_iconsz_ == 0 ? 0.82f : cust_iconsz_ == 2 ? 1.2f : 1.0f);''')
s = rep(s, '''                const std::uint32_t t = psplay::load_texture(
                    std::string("/app0/assets/icons/") + kIF[i] + ".jpg");
                if (t)
                {
                    list.image(t, {cx - s / 2, cy - s / 2, s, s}, gfx::kFullUv, kWhite,
                               10.0f);
                    return true;
                }''', '''                // v7.32: tema icone (originali, oppure monocromatiche colorate)
                const bool mono = icon_theme_ > 0;
                const std::uint32_t t = psplay::load_texture(
                    std::string(mono ? "/app0/assets/icons/mono/" : "/app0/assets/icons/") + kIF[i] + ".jpg");
                if (t)
                {
                    list.image(t, {cx - s / 2, cy - s / 2, s, s}, gfx::kFullUv, mono ? icon_tint() : kWhite,
                               10.0f);
                    return true;
                }''')

# ---------------------------------------------------------------- marchio in basso a destra
s = rep(s, '''        // v5.7: in alto a destra solo logo trasparente + crediti autore
        {
            draw_logo(list, 1788.0f, 10, 40);
            ui::text(list, fonts.regular, "By InsideMatrixDev", 1860, 56, 17,
                     Color::rgb(0x9aa2b0), gfx::Align::right);
            ui::text(list, fonts.semibold, "https://ko-fi.com/insidematrixdev", 1860, 80,
                     19, kWhite.with_alpha(0.92f), gfx::Align::right);
        }''', '''        // v7.32: logo e crediti spostati in basso a destra (draw_hero)''')
s = rep(s, '''        // v5.7: in basso a destra solo il Web Control Panel (QR + URL)
        draw_qr_small(list, webpanel_.url(), 1670, 820, 150);
        ui::text(list, fonts.semibold, "WEB CONTROL PANEL", 1745, 984, 16,
                 page_accent_, gfx::Align::center, 1.5f);
        ui::text(list, fonts.regular, webpanel_.url().c_str(), 1745, 1008, 17,
                 kWhite.with_alpha(0.75f), gfx::Align::center);''', '''        // v7.32: in basso a destra solo logo, autore e link ko-fi (niente QR ne' altre scritte)
        draw_logo(list, 1788.0f, 934.0f, 44);
        ui::text(list, fonts.regular, "By InsideMatrixDev", 1860, 1008, 17, Color::rgb(0x9aa2b0), gfx::Align::right);
        ui::text(list, fonts.semibold, "https://ko-fi.com/insidematrixdev", 1860, 1034, 19,
                 kWhite.with_alpha(0.92f), gfx::Align::right);''')

# ---------------------------------------------------------------- pulsanti di aiuto tradotti
s = rep(s, '''        page_hints(h, status, status_col);''', '''        page_hints(h, status, status_col);
        for (ui::Hint &x : h) // v7.32: etichette nella lingua scelta
            x.label = hint_tr(x.label);''')

# ---------------------------------------------------------------- Impostazioni: sezione 7
s = rep(s, '''            {T("Sleep timer", "Timer spegnimento"), &sleep_min_, 0, 4, kSleep},
        };''', '''            {T("Sleep timer", "Timer spegnimento"), &sleep_min_, 0, 4, kSleep},
            // v7.32: PERSONALIZZAZIONE
            {T("Icon theme", "Tema icone"), &icon_theme_, 0, kIconThemes - 1, nullptr},
            {T("Tile color", "Colore dei tile"), &tile_color_mode_, 0, 1, nullptr},
            {T("Accent color", "Colore accento"), &accent_idx_, 0, kAccN - 1, kAccNames},
            {T("Font", "Font interfaccia"), &font_idx_, 0, 1, kFonts},
            {T("Tile corners", "Angoli dei tile"), &cust_corner_, 0, 2, nullptr},
            {T("Icon size", "Dimensione icone"), &cust_iconsz_, 0, 2, nullptr},
            {T("Tile background", "Sfondo dei tile"), &cust_tilebg_, 0, 2, nullptr},
        };''')
s = rep(s, '''        static const int kFirst[6] = {0, 3, 7, 16, 22, 28};
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            settings_section_ =
                (settings_section_ + (input.is_pressed(Action::page_next) ? 1 : 5)) % 6;''', '''        static const int kFirst[7] = {0, 3, 7, 16, 22, 28, 36};
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            settings_section_ =
                (settings_section_ + (input.is_pressed(Action::page_next) ? 1 : 6)) % 7;''')
s = rep(s, '''        static const int kLast[6] = {2, 6, 15, 21, 27, 35};
        const int first = kFirst[settings_section_], last = kLast[settings_section_];
        if (settings_sel_ < first || settings_sel_ > last)''', '''        static const int kLast[7] = {2, 6, 15, 21, 27, 35, 42};
        const int first = kFirst[settings_section_], last = kLast[settings_section_];
        if (settings_sel_ < first || settings_sel_ > last)''')
s = rep(s, '''            if (settings_sel_ == 33)
                if (FILE *f = std::fopen(psplay::dp("/data/ps_play/font.txt"), "wb"))''', '''            if (settings_sel_ >= 36) // v7.32: personalizzazione
                cust_save();
            if (settings_sel_ == 33 || settings_sel_ == 39)
                if (FILE *f = std::fopen(psplay::dp("/data/ps_play/font.txt"), "wb"))''')
# disegno
s = rep(s, '''        Row rows[36];''', '''        Row rows[43];''')
s = rep(s, '''        std::snprintf(rows[35].value, 32, "%s", kSleep[std::clamp(sleep_min_, 0, 4)]);''',
        '''        std::snprintf(rows[35].value, 32, "%s", kSleep[std::clamp(sleep_min_, 0, 4)]);
        // v7.32: personalizzazione
        rows[36] = {T("Icon theme", "Tema icone"), ""};
        rows[37] = {T("Tile color", "Colore dei tile"), ""};
        rows[38] = {T("Accent color", "Colore accento"), ""};
        rows[39] = {T("Font", "Font interfaccia"), ""};
        rows[40] = {T("Tile corners", "Angoli dei tile"), ""};
        rows[41] = {T("Icon size", "Dimensione icone"), ""};
        rows[42] = {T("Tile background", "Sfondo dei tile"), ""};
        std::snprintf(rows[36].value, 32, "%s", icon_theme_name(icon_theme_));
        std::snprintf(rows[37].value, 32, "%s", tile_color_mode_ ? T("Per section", "Per sezione")
                                                                  : T("Same for all", "Uguale per tutti"));
        std::snprintf(rows[38].value, 32, "%s", kAccNames[std::clamp(accent_idx_, 0, kAccN - 1)]);
        std::snprintf(rows[39].value, 32, "%s", kFonts[std::clamp(font_idx_, 0, 1)]);
        std::snprintf(rows[40].value, 32, "%s", cust_corner_ == 1 ? T("Square", "Squadrati")
                                                : cust_corner_ == 2 ? T("Extra round", "Molto arrotondati")
                                                                    : T("Rounded", "Arrotondati"));
        std::snprintf(rows[41].value, 32, "%s", cust_iconsz_ == 0 ? T("Small", "Piccole")
                                                : cust_iconsz_ == 2 ? T("Large", "Grandi")
                                                                    : T("Normal", "Normali"));
        std::snprintf(rows[42].value, 32, "%s", cust_tilebg_ == 1 ? T("Glass", "Vetro")
                                                : cust_tilebg_ == 2 ? T("Tinted", "Colorato")
                                                                    : T("Black", "Nero"));''')
s = rep(s, '''        const char *const kSecNames[6] = {T("PROFILE", "PROFILO"), "AUDIO",
                                          T("VIDEO & SUBS", "VIDEO E SUB"),
                                          T("GENERAL", "GENERALE"),
                                          T("SYSTEM", "SISTEMA"), "APP"};
        static const int kFirst[6] = {0, 3, 7, 16, 22, 28};
        static const int kLast[6] = {2, 6, 15, 21, 27, 35};
        float tx = kMargin - 10;
        for (int i = 0; i < 6; ++i)''', '''        const char *const kSecNames[7] = {T("PROFILE", "PROFILO"), "AUDIO",
                                          T("VIDEO & SUBS", "VIDEO E SUB"),
                                          T("GENERAL", "GENERALE"),
                                          T("SYSTEM", "SISTEMA"), "APP",
                                          T("CUSTOMIZATION", "PERSONALIZZAZIONE")};
        static const int kFirst[7] = {0, 3, 7, 16, 22, 28, 36};
        static const int kLast[7] = {2, 6, 15, 21, 27, 35, 42};
        float tx = kMargin - 10;
        for (int i = 0; i < 7; ++i)''')
s = rep(s, '''        ui::text(list, fonts.regular, "L1 / R1: cambia sezione", 1834, 312, 19,
                 kWhite.with_alpha(0.45f), gfx::Align::right);''', '''        // v7.32: tolto "L1 / R1: cambia sezione" (gia' nel sottotitolo; spazio per la 7a sezione)''')
# caricamento preferenze
s = rep(s, '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/font.txt"), "rb"))''', '''        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/custom.txt"), "rb")) // v7.32
        {
            int a = 0, b = 0, c = 0, d = 1, e = 0;
            if (std::fscanf(f, "%d %d %d %d %d", &a, &b, &c, &d, &e) == 5)
            {
                icon_theme_ = std::clamp(a, 0, kIconThemes - 1);
                tile_color_mode_ = std::clamp(b, 0, 1);
                cust_corner_ = std::clamp(c, 0, 2);
                cust_iconsz_ = std::clamp(d, 0, 2);
                cust_tilebg_ = std::clamp(e, 0, 2);
            }
            std::fclose(f);
        }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/font.txt"), "rb"))''')
# servizi: separatore disponibile nei font
s = rep(s, '''            path += (path.empty() ? "" : "  \\xE2\\x80\\xBA  ") + p.second;''',
        '''            path += (path.empty() ? "" : "  \\xE2\\x86\\x92  ") + p.second; // v7.32: freccia presente nei font''')
# membri e helper
s = rep(s, '''    int font_idx_ = 0;''', '''    int font_idx_ = 0;
    // ---- v7.32: personalizzazione
    static constexpr int kIconThemes = 2 + kAccN; // originali, bianche, accento, 15 colori
    int icon_theme_ = 0, tile_color_mode_ = 0, cust_corner_ = 0, cust_iconsz_ = 1, cust_tilebg_ = 0;
    Color tile_color(const Tile &t) const
    {
        // giochi e Shop hanno il proprio colore; gli altri lo stesso (accento, o verde con Auto)
        if (tile_color_mode_ == 1 || !t.data.empty() || t.name == "Shop")
            return accent_or(t.accent);
        return accent_or(Color::rgb(0x7ee2a8));
    }
    Color icon_tint() const
    {
        if (icon_theme_ <= 1)
            return kWhite;
        if (icon_theme_ == 2)
            return accent_or(Color::rgb(0x7ee2a8));
        return Color::rgb(kAccRgb[std::clamp(icon_theme_ - 2, 1, kAccN - 1)]);
    }
    const char *icon_theme_name(int t) const
    {
        if (t <= 0)
            return T("Original colors", "Colori originali");
        if (t == 1)
            return T("White", "Bianche");
        if (t == 2)
            return T("Accent color", "Colore accento");
        const int i = std::clamp(t - 2, 1, kAccN - 1);
        return lang_ == 1 ? kAccIt[i] : kAccEn[i];
    }
    void cust_save() const
    {
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/custom.txt"), "wb"))
        {
            std::fprintf(f, "%d %d %d %d %d\\n", icon_theme_, tile_color_mode_, cust_corner_, cust_iconsz_,
                         cust_tilebg_);
            std::fclose(f);
        }
    }
    // pulsanti di aiuto: italiano (chiave), inglese, spagnolo, francese, tedesco
    const char *hint_tr(const char *it) const
    {
        static const char *const kHints[][5] = {
''' + table + '''
        };
        if (!it || lang_ == 1)
            return it;
        const int col = lang_ == 2 ? 2 : lang_ == 3 ? 3 : lang_ == 4 ? 4 : 1;
        for (const auto &row : kHints)
            if (std::strcmp(row[0], it) == 0)
                return row[col];
        return it;
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v732_c_custom: ok (%d voci di aiuto)' % len(HINTS))
