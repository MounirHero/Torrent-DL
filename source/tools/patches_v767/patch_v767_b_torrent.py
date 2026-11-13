# v7.67 (b): Torrent
#  - i torrent scaricano in /data/ps_play/torrents (prima: /data/ps_play/downloads, insieme a
#    tutto il resto); sessione libtransmission con la stessa cartella predefinita
#  - avvio da file .torrent: si passava il solo NOME del file, senza cartella, quindi non
#    veniva trovato; ora il percorso completo. La lista mostra solo i .torrent (i contenuti
#    scaricati stanno nella stessa cartella e non vanno avviati)
#  - intestazione corretta: "cartella torrents", non "downloads"
#  - una nuova ricerca porta il cursore sul PRIMO risultato (prima la lista teneva la vecchia
#    posizione e sembrava partire dal fondo)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

c = load('src/vendor/ppbt/pp_bt_download.c')
c = rep(c, '''    bt4_mkdir_p("/data/ps_play/downloads");

    tr_variantInitDict(&d, 0);''', '''    bt4_mkdir_p("/data/ps_play/torrents"); /* v7.67: i torrent nella loro cartella */

    tr_variantInitDict(&d, 0);''')
c = rep(c, '''    tr_variantDictAddStr (&d, TR_KEY_download_dir,              "/data/ps_play/downloads");''',
        '''    tr_variantDictAddStr (&d, TR_KEY_download_dir,              "/data/ps_play/torrents");''')
save('src/vendor/ppbt/pp_bt_download.c', c)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''            const int sl = pp_bt_dl_start_magnet(m.c_str(), psplay::Downloader::kDir());''',
        '''            const int sl = pp_bt_dl_start_magnet(m.c_str(), psplay::dp("/data/ps_play/torrents")); // v7.67''')
s = rep(s, '''                    tr_start_rc_ = pp_bt_dl_start_torrent_file(tf.c_str(), psplay::Downloader::kDir());''',
        '''                    tr_start_rc_ = pp_bt_dl_start_torrent_file(tf.c_str(), psplay::dp("/data/ps_play/torrents")); // v7.67''')
s = rep(s, '''            while (dirent *de = ::readdir(dir))
            {
                if (de->d_name[0] != '.')
                    torrent_files_.push_back(de->d_name);
            }
            ::closedir(dir);
        }
        files_sel_ = 0;
    }''', '''            while (dirent *de = ::readdir(dir))
            {
                // v7.67: solo i .torrent, con il percorso completo (prima il solo nome: l'avvio
                // non trovava il file). I contenuti scaricati stanno nella stessa cartella.
                const std::size_t nl = std::strlen(de->d_name);
                if (de->d_name[0] != '.' && nl > 8 && ::strcasecmp(de->d_name + nl - 8, ".torrent") == 0)
                    torrent_files_.push_back(std::string(psplay::dp("/data/ps_play/torrents")) + "/" + de->d_name);
            }
            ::closedir(dir);
        }
        std::sort(torrent_files_.begin(), torrent_files_.end());
        files_sel_ = 0;
    }''')
s = rep(s, '''            h.title = T(".torrent files in the downloads folder", "File .torrent nella cartella downloads");''',
        '''            h.title = T(".torrent files in /data/ps_play/torrents", "File .torrent in /data/ps_play/torrents");''')
s = rep(s, '''            h.title = "Attivi";
            h.header = true;
            v.push_back(std::move(h));
        }
        add_bt_rows(v);
        if (!tr_results_.empty())
        {
            ui::ListItem h;
            h.title = "Risultati: " + tor_query_;''', '''            h.title = T("Active", "Attivi");
            h.header = true;
            v.push_back(std::move(h));
        }
        add_bt_rows(v);
        int first_result = -1;
        if (!tr_results_.empty())
        {
            ui::ListItem h;
            h.title = T("Results: ", "Risultati: ") + tor_query_;''')
s = rep(s, '''                it.tag = static_cast<int>(i);
                v.push_back(std::move(it));
            }
        }
        if (!torrent_files_.empty())''', '''                it.tag = static_cast<int>(i);
                if (first_result < 0)
                    first_result = static_cast<int>(v.size());
                v.push_back(std::move(it));
            }
        }
        if (!torrent_files_.empty())''')
s = rep(s, '''        rebuild_keep(tr_list_, std::move(v));
    }

    void tr_start_magnet(''', '''        rebuild_keep(tr_list_, std::move(v));
        if (tr_new_results_ && first_result >= 0) // v7.67: nuova ricerca: dal primo risultato
        {
            tr_list_.set_focus(first_result);
            tr_new_results_ = false;
        }
    }

    void tr_start_magnet(''')
s = rep(s, '''            tr_results_ = ts_res_;
            tr_note_ = ts_netfail_''', '''            tr_results_ = ts_res_;
            tr_new_results_ = true; // v7.67
            tr_note_ = ts_netfail_''')
s = rep(s, '''    std::vector<pp_ts_result> tr_results_;''', '''    std::vector<pp_ts_result> tr_results_;
    bool tr_new_results_ = false; // v7.67: cursore sul primo risultato alla prossima ricostruzione''')
save('src/concepts/psplay.cpp', s)
print('patch_v767_b_torrent: ok')
