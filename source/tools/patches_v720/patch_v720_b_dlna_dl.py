# v7.20: DLNA visibile agli altri dispositivi e QR della pagina Download
#  - DLNA: il risponditore SSDP annuncia http://<ip>:2124/dlna/device.xml, ma dalla v7.15 sulla
#    2124 risponde il WebUI dell'ELF, che quelle pagine non le ha -> telefoni/TV non potevano
#    usare la console come renderer. Il WebUI prevede un aggancio (pp_proxy_should_take /
#    pp_proxy_conn, richiesta letta con MSG_PEEK, quindi intatta): ora i percorsi /dlna/ passano
#    al codice DLNA nativo (device.xml, avtransport.xml, control), senza toccare pp_webui.c.
#  - Download: QR grande a destra verso la casella di aggiunta link del WebUI (#dl, routing
#    del WebUI dell'ELF), indirizzo scritto sotto; elenco di tutte le fonti a sinistra.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel):
    return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s):
    io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new):
    assert s.count(old) == 1, (old[:70], s.count(old))
    return s.replace(old, new)

w = load('src/psplay/webpanel.cpp')
assert w.rstrip().endswith('} // namespace psplay')
w = w.rstrip()[:-len('} // namespace psplay')] + r'''// v7.20: richieste /dlna/ consegnate dal WebUI dell'ELF (porta 2124) tramite pp_proxy_conn.
// La richiesta e' ancora nel socket (il WebUI la legge con MSG_PEEK).
void dlna_conn(int fd)
{
    timeval tv {};
    tv.tv_sec = 4;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    std::string req;
    char buf[8192];
    std::size_t need = std::string::npos;
    while (req.size() < 65536)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        req.append(buf, static_cast<std::size_t>(n));
        const std::size_t he = req.find("\r\n\r\n");
        if (he == std::string::npos)
            continue;
        if (need == std::string::npos)
        {
            std::size_t cl = 0;
            const std::size_t k = req.find("Content-Length:");
            const std::size_t k2 = req.find("content-length:");
            const std::size_t at = k != std::string::npos ? k : k2;
            if (at != std::string::npos && at < he)
                cl = static_cast<std::size_t>(std::strtoul(req.c_str() + at + 15, nullptr, 10));
            need = he + 4 + cl;
        }
        if (req.size() >= need)
            break;
    }
    char method[8] = "", path[512] = "";
    std::sscanf(req.c_str(), "%7s %511s", method, path);
    const std::string p = path;
    if (p.rfind("/dlna/device.xml", 0) == 0)
        send_response(fd, "text/xml; charset=utf-8", dlna_device_xml(WebPanel::local_ip()));
    else if (p.rfind("/dlna/avtransport.xml", 0) == 0)
        send_response(fd, "text/xml; charset=utf-8", kScpdXml);
    else if (p.rfind("/dlna/control", 0) == 0 && std::strcmp(method, "POST") == 0)
    {
        const std::size_t u0 = req.find("<CurrentURI>");
        const std::size_t u1 = req.find("</CurrentURI>");
        if (u0 != std::string::npos && u1 != std::string::npos && u1 > u0 + 12)
            append_line(psplay::dp("/data/ps_play/player_cmd.txt"),
                        "stream|" + req.substr(u0 + 12, u1 - u0 - 12) + "|Cast DLNA");
        send_response(fd, "text/xml; charset=utf-8",
                      "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body/></s:Envelope>");
    }
    else
        send_response(fd, "text/plain", "not found");
    ::close(fd);
}

} // namespace psplay

extern "C" void psplay_dlna_conn(int fd)
{
    psplay::dlna_conn(fd);
}
'''
save('src/psplay/webpanel.cpp', w)

g = load('src/ppcore/ppcore_webui_glue.cpp')
g = rep(g, '''int pp_proxy_should_take(const char *path, const char *ua)
{
    (void)path;
    (void)ua;
    return 0;
}
void pp_proxy_conn(int fd)
{
    if (fd >= 0)
        ::close(fd);
}''', '''// v7.20: le pagine DLNA (device.xml, avtransport, control) le serve il codice nativo
void psplay_dlna_conn(int fd);
int pp_proxy_should_take(const char *path, const char *ua)
{
    (void)ua;
    return path && std::strncmp(path, "/dlna/", 6) == 0;
}
void pp_proxy_conn(int fd)
{
    if (fd >= 0)
        psplay_dlna_conn(fd);
}''')
save('src/ppcore/ppcore_webui_glue.cpp', g)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''            list_setup(dl_list_);
            dl_dirty_ = true;''', '''            list_setup(dl_list_);
            dl_list_.set_bounds({kMargin, 268, 1300, 740}); // v7.20: QR a destra
            dl_dirty_ = true;''')
s = rep(s, '''        page_header(list, "Tools", "Download");
        ui::text(list, context_.fonts.regular,
                 "File in /data/ps_play/downloads  \\xC2\\xB7  la coda riparte da sola al riavvio  \\xC2\\xB7  "
                 "chiavi debrid in config/realdebrid.key o torbox.key",
                 48, 232, 18, kWhite.with_alpha(0.5f));''', '''        page_header(list, "Media & tools", "Download");
        ui::text(list, context_.fonts.regular,
                 "Shop, torrent, link e telefono in un'unica coda  \\xC2\\xB7  file in /data/ps_play/downloads  "
                 "\\xC2\\xB7  riprende da sola al riavvio",
                 48, 232, 18, kWhite.with_alpha(0.5f));
        // v7.20: QR grande verso la casella "aggiungi link" del WebUI
        const std::string base = webpanel_.url();
        const Rect panel{1340, 268, 1872 - 1340, 740};
        list.rounded_rect(panel, 22, Color::rgb(0x0d1220, 0.85f));
        ui::text(list, context_.fonts.semibold, "AGGIUNGI DAL TELEFONO", panel.cx(), panel.y + 52, 22, page_accent_,
                 gfx::Align::center, 2.0f);
        if (!base.empty())
        {
            const std::string url = base + "/#dl";
            draw_qr_small(list, url, panel.cx() - 170, panel.y + 90, 340);
            ui::paragraph(list, context_.fonts.regular, url.c_str(), panel.x + 30, panel.y + 470, 22, panel.w - 60,
                          30, kWhite.with_alpha(0.9f), 2);
            ui::paragraph(list, context_.fonts.regular,
                          "Inquadra il QR: si apre la pagina Download del WebUI, incolla un link e parte qui.",
                          panel.x + 30, panel.y + 560, 19, panel.w - 60, 27, kWhite.with_alpha(0.55f), 4);
        }
        else
            ui::paragraph(list, context_.fonts.regular, "Rete non disponibile: collega la console per usare il QR.",
                          panel.x + 30, panel.y + 120, 20, panel.w - 60, 28, kWhite.with_alpha(0.6f), 3);''')
save('src/concepts/psplay.cpp', s)
print('patch_v720_b_dlna_dl: ok')
