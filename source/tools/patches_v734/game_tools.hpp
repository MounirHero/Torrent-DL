// PS Play Native GL v7.34 - strumenti per gioco: salvataggi (backup/ripristino), cheat, trofei.
// Nessuna dipendenza dall'interfaccia: funzioni sincrone (da chiamare in un thread di lavoro).
#pragma once

#include "mbedtls/aes.h"
#include "ppcore/cJSON.h"
#include "psplay/plog.hpp"
#include "psplay/zip.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace psplay
{
namespace gt
{

// ------------------------------------------------------------------ file system
inline bool is_dir(const std::string &p)
{
    struct stat st {};
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
inline std::vector<std::string> list_dir(const std::string &p)
{
    std::vector<std::string> out;
    if (DIR *d = ::opendir(p.c_str()))
    {
        while (dirent *de = ::readdir(d))
            if (de->d_name[0] != '.')
                out.push_back(de->d_name);
        ::closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}
inline void mkdirs(const std::string &p)
{
    for (std::size_t i = 1; i <= p.size(); ++i)
        if (i == p.size() || p[i] == '/')
            ::mkdir(p.substr(0, i).c_str(), 0777);
}
struct CopyStats
{
    long long bytes = 0;
    int files = 0, errors = 0;
};
inline bool copy_file(const std::string &src, const std::string &dst, CopyStats &st)
{
    FILE *in = std::fopen(src.c_str(), "rb");
    if (!in)
    {
        ++st.errors;
        return false;
    }
    FILE *out = std::fopen(dst.c_str(), "wb");
    if (!out)
    {
        std::fclose(in);
        ++st.errors;
        return false;
    }
    static thread_local char buf[1 << 16];
    bool ok = true;
    for (;;)
    {
        const std::size_t n = std::fread(buf, 1, sizeof(buf), in);
        if (n == 0)
            break;
        if (std::fwrite(buf, 1, n, out) != n)
        {
            ok = false;
            break;
        }
        st.bytes += static_cast<long long>(n);
    }
    std::fclose(in);
    if (std::fclose(out) != 0)
        ok = false;
    ok ? ++st.files : ++st.errors;
    return ok;
}
inline void copy_tree(const std::string &src, const std::string &dst, CopyStats &st, int depth = 0)
{
    if (depth > 12)
        return;
    mkdirs(dst);
    for (const std::string &n : list_dir(src))
    {
        const std::string s = src + "/" + n, d = dst + "/" + n;
        if (is_dir(s))
            copy_tree(s, d, st, depth + 1);
        else
            copy_file(s, d, st);
    }
}

// ------------------------------------------------------------------ salvataggi
// utenti della console: cartelle /user/home/<id esadecimale>
inline std::vector<std::string> users()
{
    std::vector<std::string> out;
    for (const std::string &n : list_dir("/user/home"))
        if (n.size() >= 6 && n.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
            out.push_back(n);
    return out;
}

// cartelle dei salvataggi di un gioco: /user/home/<utente>/<qualsiasi "savedata*">/<TitleID>
inline std::vector<std::string> find_saves(const std::string &tid)
{
    std::vector<std::string> out;
    for (const std::string &u : users())
    {
        const std::string home = "/user/home/" + u;
        for (const std::string &sub : list_dir(home))
            if (sub.find("savedata") != std::string::npos && is_dir(home + "/" + sub + "/" + tid))
                out.push_back(home + "/" + sub + "/" + tid);
    }
    return out;
}

// diagnosi: struttura di /user/home e delle cartelle dei trofei (una volta per sessione)
inline void log_layout()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    for (const std::string &u : users())
    {
        std::string line;
        for (const std::string &sub : list_dir("/user/home/" + u))
            line += sub + "(" + std::to_string(list_dir("/user/home/" + u + "/" + sub).size()) + ") ";
        PPL_I("gametools", "/user/home/%s: %s", u.c_str(), line.c_str());
    }
    for (const char *root : {"/user/trophy", "/user/trophy2", "/system_data/priv/trophy", "/user/home"})
    {
        const auto v = list_dir(root);
        std::string line;
        for (std::size_t i = 0; i < v.size() && i < 12; ++i)
            line += v[i] + " ";
        PPL_I("gametools", "%s: %zu voci %s", root, v.size(), line.c_str());
    }
}

inline std::string stamp()
{
    char b[32];
    const std::time_t t = std::time(nullptr);
    std::tm tm {};
    localtime_r(&t, &tm);
    std::strftime(b, sizeof(b), "%Y-%m-%d_%H-%M-%S", &tm);
    return b;
}

// backup: <root>/<TitleID>/<data_ora>[_suffisso]/<utente>__<cartella>/... + sources.txt
inline bool backup_saves(const std::string &root, const std::string &tid, const std::string &suffix,
                         std::string &dir_out, CopyStats &st, std::string &msg)
{
    const auto src = find_saves(tid);
    if (src.empty())
    {
        msg = "nessun salvataggio trovato per " + tid;
        return false;
    }
    dir_out = root + "/" + tid + "/" + stamp() + suffix;
    mkdirs(dir_out);
    std::string sources;
    for (const std::string &s : src)
    {
        // /user/home/<u>/<sub>/<tid> -> <u>__<sub>
        const std::size_t a = std::strlen("/user/home/");
        const std::string rest = s.substr(a);                  // <u>/<sub>/<tid>
        const std::string u = rest.substr(0, rest.find('/'));
        const std::string sub = rest.substr(u.size() + 1, rest.rfind('/') - u.size() - 1);
        const std::string rel = u + "__" + sub;
        copy_tree(s, dir_out + "/" + rel, st);
        sources += rel + "|" + s + "\n";
    }
    if (FILE *f = std::fopen((dir_out + "/sources.txt").c_str(), "wb"))
    {
        std::fputs(sources.c_str(), f);
        std::fclose(f);
    }
    PPL_I("gametools", "backup %s -> %s: %d file, %lld B, %d errori", tid.c_str(), dir_out.c_str(), st.files,
          st.bytes, st.errors);
    msg = std::to_string(st.files) + " file";
    return st.errors == 0;
}

inline std::vector<std::string> list_backups(const std::string &root, const std::string &tid)
{
    auto v = list_dir(root + "/" + tid);
    std::sort(v.rbegin(), v.rend()); // piu' recenti prima
    return v;
}

// ripristino: copia il backup sopra le cartelle d'origine (prima, backup di sicurezza)
inline bool restore_saves(const std::string &root, const std::string &tid, const std::string &backup,
                          CopyStats &st, std::string &msg)
{
    const std::string dir = root + "/" + tid + "/" + backup;
    FILE *f = std::fopen((dir + "/sources.txt").c_str(), "rb");
    if (!f)
    {
        msg = "backup senza sources.txt";
        return false;
    }
    std::vector<std::pair<std::string, std::string>> map;
    char line[1024];
    while (std::fgets(line, sizeof(line), f))
    {
        std::string s = line;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        const std::size_t bar = s.find('|');
        if (bar != std::string::npos)
            map.push_back({s.substr(0, bar), s.substr(bar + 1)});
    }
    std::fclose(f);
    if (map.empty())
    {
        msg = "backup vuoto";
        return false;
    }
    std::string safety_dir, safety_msg;
    CopyStats safety;
    if (!find_saves(tid).empty())
        backup_saves(root, tid, "_prima_del_ripristino", safety_dir, safety, safety_msg);
    for (const auto &m : map)
        copy_tree(dir + "/" + m.first, m.second, st);
    PPL_I("gametools", "ripristino %s da %s: %d file, %d errori", tid.c_str(), backup.c_str(), st.files, st.errors);
    msg = std::to_string(st.files) + " file";
    return st.errors == 0;
}

// ------------------------------------------------------------------ cheat (database GoldHEN)
struct CheatFile
{
    std::string entry, version, format; // nome nel database, versione del gioco, json/shn/mc4
};
inline std::vector<CheatFile> cheat_files(const std::string &zip_path, const std::string &tid)
{
    std::vector<CheatFile> out;
    std::vector<psplay::ZipEntry> all;
    if (!psplay::zip_list(zip_path.c_str(), all))
        return out;
    const std::string pre = tid + "_";
    for (const auto &e : all)
        if (e.name.rfind(pre, 0) == 0)
        {
            CheatFile c;
            c.entry = e.name;
            const std::size_t a = pre.size(), b = e.name.find('_', a);
            c.version = b == std::string::npos ? "" : e.name.substr(a, b - a);
            c.format = e.name.substr(e.name.rfind('.') + 1);
            out.push_back(std::move(c));
        }
    return out;
}

// estrae una voce del database in dest (percorso completo del file)
inline bool cheat_extract(const std::string &zip_path, const std::string &entry, const std::string &dest)
{
    std::vector<psplay::ZipEntry> all;
    if (!psplay::zip_list(zip_path.c_str(), all))
        return false;
    for (const auto &e : all)
        if (e.name == entry)
        {
            FILE *f = std::fopen(zip_path.c_str(), "rb");
            if (!f)
                return false;
            mkdirs(dest.substr(0, dest.rfind('/')));
            const bool ok = psplay::zip_extract_one(f, e, dest);
            std::fclose(f);
            return ok;
        }
    return false;
}

// nomi dei cheat di un file (json: mods[].name; shn: <Cheat Text="...">; mc4: cifrato)
inline std::vector<std::string> cheat_names(const std::string &file, const std::string &format)
{
    std::vector<std::string> out;
    FILE *f = std::fopen(file.c_str(), "rb");
    if (!f)
        return out;
    std::string body;
    char buf[8192];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0 && body.size() < (4u << 20))
        body.append(buf, n);
    std::fclose(f);
    if (format == "json")
    {
        cJSON *root = cJSON_Parse(body.c_str());
        const cJSON *mods = cJSON_GetObjectItemCaseSensitive(root, "mods");
        for (int i = 0; cJSON_IsArray(mods) && i < cJSON_GetArraySize(mods); ++i)
        {
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(mods, i), "name");
            if (cJSON_IsString(nm) && nm->valuestring)
                out.push_back(nm->valuestring);
        }
        cJSON_Delete(root);
    }
    else if (format == "shn")
    {
        std::size_t p = 0;
        while ((p = body.find("<Cheat Text=\"", p)) != std::string::npos)
        {
            p += 13;
            const std::size_t e = body.find('"', p);
            if (e == std::string::npos)
                break;
            out.push_back(body.substr(p, e - p));
            p = e;
        }
    }
    return out;
}

// ------------------------------------------------------------------ trofei (PS4: sce_sys/trophy/trophy00.trp)
struct TrpEntry
{
    std::string name;
    unsigned long long offset = 0, size = 0;
};
inline unsigned long long be64(const unsigned char *p)
{
    unsigned long long v = 0;
    for (int i = 0; i < 8; ++i)
        v = (v << 8) | p[i];
    return v;
}
inline unsigned be32(const unsigned char *p)
{
    return (unsigned(p[0]) << 24) | (unsigned(p[1]) << 16) | (unsigned(p[2]) << 8) | p[3];
}
// contenitore TRP: intestazione 0x40 (magic DC A2 4D 00), poi voci da 0x40 byte
inline bool trp_list(const std::string &path, std::vector<TrpEntry> &out)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    unsigned char h[0x40];
    bool ok = std::fread(h, 1, sizeof(h), f) == sizeof(h) && be32(h) == 0xDCA24D00u;
    if (ok)
    {
        const unsigned count = be32(h + 0x10), esz = be32(h + 0x14);
        ok = count > 0 && count < 4096 && esz >= 0x40 && esz <= 0x100;
        std::vector<unsigned char> e(esz);
        for (unsigned i = 0; ok && i < count; ++i)
        {
            if (std::fread(e.data(), 1, esz, f) != esz)
            {
                ok = false;
                break;
            }
            TrpEntry t;
            t.name.assign(reinterpret_cast<const char *>(e.data()), strnlen(reinterpret_cast<const char *>(e.data()), 32));
            t.offset = be64(e.data() + 0x20);
            t.size = be64(e.data() + 0x28);
            out.push_back(std::move(t));
        }
    }
    std::fclose(f);
    return ok && !out.empty();
}
inline bool trp_read(const std::string &path, const TrpEntry &e, std::string &data)
{
    if (e.size == 0 || e.size > (16u << 20))
        return false;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    data.resize(static_cast<std::size_t>(e.size));
    const bool ok = std::fseek(f, static_cast<long>(e.offset), SEEK_SET) == 0 &&
                    std::fread(&data[0], 1, data.size(), f) == data.size();
    std::fclose(f);
    return ok;
}

// ESFM (TROP*.ESFM): AES-128-CBC; chiave = AES-128-CBC(chiave trofei, IV 0) dell'ID NP del gioco
// (es. NPWR12345_00, completato a 16 byte con zeri); IV = primi 16 byte del dato
inline bool esfm_decrypt(const std::string &npcommid, const std::string &in, std::string &out)
{
    static const unsigned char kTrophyKey[16] = {0x21, 0xF4, 0x1A, 0x6B, 0xAD, 0x8A, 0x1D, 0x3E,
                                                 0xCA, 0x7A, 0xD5, 0x86, 0xC1, 0x01, 0xB7, 0xA9};
    if (in.size() < 32 || (in.size() - 16) % 16 != 0)
        return false;
    unsigned char np[16] = {0}, key[16], iv0[16] = {0};
    std::memcpy(np, npcommid.data(), std::min<std::size_t>(npcommid.size(), 16));
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_enc(&aes, kTrophyKey, 128);
    mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, 16, iv0, np, key);
    unsigned char iv[16];
    std::memcpy(iv, in.data(), 16);
    out.resize(in.size() - 16);
    mbedtls_aes_setkey_dec(&aes, key, 128);
    const int rc = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, out.size(), iv,
                                         reinterpret_cast<const unsigned char *>(in.data()) + 16,
                                         reinterpret_cast<unsigned char *>(&out[0]));
    mbedtls_aes_free(&aes);
    // il risultato deve essere XML
    return rc == 0 && out.find("<trophyconf") != std::string::npos;
}

// ID NP del gioco (NPWRxxxxx_xx) da sce_sys/npbind.dat
inline std::string npcommid(const std::string &tid)
{
    FILE *f = std::fopen(("/user/app/" + tid + "/sce_sys/npbind.dat").c_str(), "rb");
    if (!f)
        return "";
    std::string b(65536, '\0');
    b.resize(std::fread(&b[0], 1, b.size(), f));
    std::fclose(f);
    for (std::size_t p = b.find("NPWR"); p != std::string::npos; p = b.find("NPWR", p + 1))
        if (p + 12 <= b.size() && b[p + 9] == '_')
            return b.substr(p, 12);
    return "";
}

struct Trophy
{
    std::string id, name, detail, type, icon; // type: P/G/S/B; icon = PNG estratta
    bool hidden = false;
};

inline std::string xml_attr(const std::string &tag, const char *attr)
{
    const std::string k = std::string(attr) + "=\"";
    const std::size_t a = tag.find(k);
    if (a == std::string::npos)
        return "";
    const std::size_t b = tag.find('"', a + k.size());
    return b == std::string::npos ? "" : tag.substr(a + k.size(), b - a - k.size());
}
inline std::string xml_text(const std::string &s, const char *tag)
{
    const std::string o = std::string("<") + tag + ">", c = std::string("</") + tag + ">";
    const std::size_t a = s.find(o);
    if (a == std::string::npos)
        return "";
    const std::size_t b = s.find(c, a);
    return b == std::string::npos ? "" : s.substr(a + o.size(), b - a - o.size());
}

// elenco dei trofei di un gioco PS4; icone estratte in cache_dir. note = esito per l'interfaccia
inline std::vector<Trophy> trophies(const std::string &tid, const std::string &cache_dir, std::string &note,
                                    std::string &game_icon)
{
    std::vector<Trophy> out;
    std::string trp;
    for (const char *rel : {"/sce_sys/trophy/trophy00.trp", "/sce_sys/trophy/TROPHY.TRP"})
        if (::access(("/user/app/" + tid + rel).c_str(), R_OK) == 0)
        {
            trp = "/user/app/" + tid + rel;
            break;
        }
    if (trp.empty())
    {
        note = is_dir("/user/app/" + tid + "/sce_sys/trophy2") ? "formato trofei PS5 (trophy2): non ancora supportato"
                                                              : "nessun file trofei nel gioco";
        PPL_I("gametools", "trofei %s: %s", tid.c_str(), note.c_str());
        return out;
    }
    std::vector<TrpEntry> ents;
    if (!trp_list(trp, ents))
    {
        note = "contenitore trofei non riconosciuto";
        PPL_W("gametools", "TRP non valido: %s", trp.c_str());
        return out;
    }
    mkdirs(cache_dir);
    // icone (PNG in chiaro)
    for (const TrpEntry &e : ents)
        if (e.name.size() > 4 && e.name.compare(e.name.size() - 4, 4, ".PNG") == 0)
        {
            const std::string dst = cache_dir + "/" + e.name;
            if (::access(dst.c_str(), R_OK) != 0)
            {
                std::string data;
                if (trp_read(trp, e, data))
                    if (FILE *f = std::fopen(dst.c_str(), "wb"))
                    {
                        std::fwrite(data.data(), 1, data.size(), f);
                        std::fclose(f);
                    }
            }
            if (e.name == "ICON0.PNG")
                game_icon = dst;
        }
    // elenco: TROP.SFM in chiaro (vecchi formati) oppure TROP.ESFM cifrato
    std::string xml;
    const std::string np = npcommid(tid);
    for (const TrpEntry &e : ents)
    {
        if (e.name == "TROP.SFM" || e.name == "TROPCONF.SFM")
        {
            std::string d;
            if (trp_read(trp, e, d) && d.find("<trophyconf") != std::string::npos && (xml.empty() || e.name == "TROP.SFM"))
                xml = d;
        }
        else if (e.name == "TROP.ESFM" && xml.empty() && !np.empty())
        {
            std::string d, plain;
            if (trp_read(trp, e, d) && esfm_decrypt(np, d, plain))
                xml = plain;
        }
    }
    if (xml.empty())
    {
        // solo icone: una voce per icona
        for (const TrpEntry &e : ents)
            if (e.name.rfind("TROP", 0) == 0 && e.name.size() == 11 && e.name.compare(7, 4, ".PNG") == 0)
                out.push_back({e.name.substr(4, 3), "Trofeo " + e.name.substr(4, 3), "", "", cache_dir + "/" + e.name, false});
        note = np.empty() ? "elenco cifrato e ID NP non trovato: solo icone" : "elenco non decifrato: solo icone";
        PPL_I("gametools", "trofei %s (%s): %zu icone, %s", tid.c_str(), np.c_str(), out.size(), note.c_str());
        return out;
    }
    for (std::size_t p = xml.find("<trophy "); p != std::string::npos; p = xml.find("<trophy ", p + 1))
    {
        const std::size_t end = xml.find("</trophy>", p);
        if (end == std::string::npos)
            break;
        const std::string block = xml.substr(p, end - p);
        const std::string tag = block.substr(0, block.find('>'));
        Trophy t;
        t.id = xml_attr(tag, "id");
        t.type = xml_attr(tag, "ttype");
        t.hidden = xml_attr(tag, "hidden") == "yes";
        t.name = xml_text(block, "name");
        t.detail = xml_text(block, "detail");
        t.icon = cache_dir + "/TROP" + t.id + ".PNG";
        out.push_back(std::move(t));
    }
    note = std::to_string(out.size()) + " trofei";
    PPL_I("gametools", "trofei %s (%s): %s", tid.c_str(), np.c_str(), note.c_str());
    return out;
}

} // namespace gt
} // namespace psplay
