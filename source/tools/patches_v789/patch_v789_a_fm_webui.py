# v7.89 (a): WebUI del file manager - QR sulla cartella corrente
#  - nella pagina File Manager dell'app il QR per il telefono compare anche DENTRO le cartelle
#    (prima solo nella radice), e punta direttamente alla cartella aperta
#  - la WebUI legge la cartella dall'hash dell'URL (#fs=/percorso): aprendo il QR dal telefono
#    si arriva subito nella stessa posizione, pronti a scaricare o caricare file
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# 1) la WebUI apre la cartella dall'hash #fs=
js = load('src/ppcore/webui_appjs.h')
js = rep(js, '"var FS={path:\'/data\', sel:null, clip:null, grid:false};\\n"',
         '"var FS={path:\'/data\', sel:null, clip:null, grid:false};\\n"\n'
         '"try{var _h=decodeURIComponent((location.hash.match(/fs=([^&]+)/)||[])[1]||\'\');'
         'if(_h&&_h[0]===\'/\'&&_h.indexOf(\'..\')<0)FS.path=_h;}catch(e){}\\n"')
save('src/ppcore/webui_appjs.h', js)

# 2) nell'app: QR sempre visibile nel file manager, con il percorso corrente nell'hash
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        if (files_cwd_.empty() && files_mode_ == FilesMode::all)
        {
            // radici: QR per caricare file dal telefono via Web Panel
            draw_qr_small(list, webpanel_.url(), 1506 - 110, 330, 220);
            ui::text(list, fonts.regular, "CARICA DAL TELEFONO", 1506, 590, 18, page_accent_,
                     gfx::Align::center, 1.5f);
            ui::text(list, fonts.regular, "Web Panel :2124", 1506, 620, 18,
                     Color::rgb(0x67748C), gfx::Align::center);
        }
        else
            fm_info_.draw(canvas);''', '''        if (files_mode_ == FilesMode::all)
        {
            // v7.89: QR del file manager, puntato alla cartella aperta (#fs=/percorso)
            std::string u = webpanel_.url();
            if (!files_cwd_.empty())
                u += "/#fs=" + files_cwd_;
            draw_qr_small(list, u, 1506 - 90, 330, 180);
            ui::text(list, fonts.regular, T("OPEN ON PHONE", "APRI SUL TELEFONO"), 1506, 540, 18, page_accent_,
                     gfx::Align::center, 1.5f);
            ui::text(list, fonts.regular, files_cwd_.empty() ? T("upload / download", "carica / scarica")
                                                             : T("this folder", "questa cartella"),
                     1506, 568, 17, Color::rgb(0x67748C), gfx::Align::center);
            if (!files_cwd_.empty())
                fm_info_.draw(canvas); // dettagli del file sotto il QR
        }
        else
            fm_info_.draw(canvas);''')
save('src/concepts/psplay.cpp', s)
print('patch_v789_a_fm_webui: ok')
