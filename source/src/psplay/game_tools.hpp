// PS Play Native GL v7.34 - strumenti per gioco: salvataggi (backup/ripristino), cheat, trofei.
// Nessuna dipendenza dall'interfaccia: funzioni sincrone (da chiamare in un thread di lavoro).
#pragma once

#include "mbedtls/aes.h"
#include "mbedtls/base64.h"
#include "ppcore/cJSON.h"
#include "psplay/plog.hpp"
#include "psplay/zip.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <cctype>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
extern "C" {   // v1.005: XML game patches
#include "ppcore/pp_game_patch.h"
#include "ppcore/pp_game_patch_apply.h"
}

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
        msg = "no save found for " + tid;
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
        msg = "backup without sources.txt";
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
        backup_saves(root, tid, "_before_restore", safety_dir, safety, safety_msg);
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
    std::string zip;                    // b98: the database it comes from (empty: an imported file, entry is its path)
    std::string base() const { return entry.substr(entry.rfind('/') + 1); }   // b98: zips from GitHub keep folders
};
// b98: a game version as numbers ("01.010.002" -> 1.10.2, "01.000.000" -> 1): "01.05" and "1.05" are the same version,
// "01.1" and "01.10" are not. Trailing zero parts do not count.
inline std::vector<long> ver_parts(const std::string &v)
{
    std::vector<long> p;
    long cur = 0;
    bool any = false;
    for (char c : v)
    {
        if (c >= '0' && c <= '9') { cur = cur * 10 + (c - '0'); any = true; if (cur > 100000000L) cur = 100000000L; }
        else if (c == '.') { p.push_back(cur); cur = 0; }
        else break;
    }
    if (any || !p.empty()) p.push_back(cur);
    while (p.size() > 1 && p.back() == 0) p.pop_back();
    return p;
}
inline bool ver_same(const std::string &a, const std::string &b)
{
    if (a.empty() || b.empty()) return false;
    const auto pa = ver_parts(a), pb = ver_parts(b);
    return !pa.empty() && pa == pb;
}
inline std::vector<CheatFile> cheat_files(const std::string &zip_path, const std::string &tid)
{
    std::vector<CheatFile> out;
    std::vector<psplay::ZipEntry> all;
    if (!psplay::zip_list(zip_path.c_str(), all))
        return out;
    const std::string pre = tid + "_";
    for (const auto &e : all)
    {   // b98: by the file's own name (GitHub's zips put it in folders); {ID}_{version}.{fmt} or {ID}_{version}_{process}.{fmt}
        const std::string n = e.name.substr(e.name.rfind('/') + 1);
        if (n.rfind(pre, 0) != 0) continue;
        const std::size_t dot = n.rfind('.');
        if (dot == std::string::npos || dot <= pre.size()) continue;
        std::string ext = n.substr(dot + 1);
        for (char &ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (ext != "json" && ext != "shn" && ext != "mc4") continue;
        CheatFile c;
        c.entry = e.name;
        c.zip = zip_path;
        const std::size_t a = pre.size(), b = n.find('_', a);
        c.version = n.substr(a, (b == std::string::npos || b > dot ? dot : b) - a);   // the version was empty without a process part
        c.format = ext;
        out.push_back(std::move(c));
    }
    return out;
}

// v10.01: the user's imported cheat files (<dir>/<TITLE>_<version>.json|shn|mc4), listed with the database's
inline std::vector<CheatFile> user_cheat_files(const std::string &dir, const std::string &tid)
{
    std::vector<CheatFile> out;
    DIR *d = ::opendir(dir.c_str());
    if (!d) return out;
    while (struct dirent *e = ::readdir(d))
    {
        const std::string n = e->d_name;
        if (n.rfind(tid, 0) != 0) continue;
        const std::size_t dot = n.rfind('.');
        if (dot == std::string::npos) continue;
        std::string ext = n.substr(dot + 1);
        for (char &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext != "json" && ext != "shn" && ext != "mc4") continue;
        CheatFile c;
        c.entry = dir + "/" + n;
        const std::size_t a = n.find('_');
        c.version = a == std::string::npos ? "" : n.substr(a + 1, (n.find('_', a + 1) == std::string::npos ? dot : n.find('_', a + 1)) - a - 1);
        c.format = ext;
        out.push_back(std::move(c));
    }
    ::closedir(d);
    return out;
}

// estrae una voce del database in dest (percorso completo del file)
inline bool cheat_extract(const std::string &zip_path, const std::string &entry, const std::string &dest)
{
    if (!entry.empty() && entry[0] == '/') // v10.01: an imported cheat file - a plain copy, not a database entry
    {
        if (entry == dest) return true;
        FILE *in = std::fopen(entry.c_str(), "rb");
        if (!in) return false;
        mkdirs(dest.substr(0, dest.rfind('/')));
        FILE *out = std::fopen(dest.c_str(), "wb");
        bool ok = out != nullptr;
        char b[16384];
        std::size_t n;
        while (ok && (n = std::fread(b, 1, sizeof b, in)) > 0) ok = std::fwrite(b, 1, n, out) == n;
        std::fclose(in);
        if (out) std::fclose(out);
        return ok;
    }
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
        note = L("Trophy container not recognised");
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


// v9.90: build a .pct table for the PS Play cheat engine (tools/cheatengine) from the selected JSON cheats of a file.
// Each JSON "mod" is a cheat with a list of {offset, on, off}; "on" bytes (hex) go to the module 0 (the game's eboot) at
// the offset. The engine keeps the original bytes itself (it reads them from the game before writing).
// v1.004: format 2 adds the ORIGINAL bytes ("off" / ValueOff) - the engine checks them before writing and finds the
// right address with them (log #71: "eboot base 0x400000" on a PS5 game, the patches went to the wrong place)
struct PctPatch { std::uint16_t module, len; std::uint64_t offset; std::uint8_t on[64]; std::uint16_t off_len = 0, pad = 0; std::uint8_t off[64]; };
inline int hexbyte(const char *h) { auto v = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }; return (v(h[0]) << 4) | v(h[1]); }
// v1.005: "90 90 90", "0x9090", "9090" -> bytes (cheat files write them all three ways; the JSON reader took fixed
// pairs of characters, so a space shifted every byte after it)
inline int hex_bytes(const std::string &in, std::uint8_t *out, int max)
{
    std::string h;
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        if (in[i] == '0' && i + 1 < in.size() && (in[i + 1] == 'x' || in[i + 1] == 'X')) { ++i; continue; }
        if (std::isxdigit(static_cast<unsigned char>(in[i]))) h += in[i];
    }
    int n = 0;
    for (std::size_t i = 0; i + 1 < h.size() && n < max; i += 2) out[n++] = static_cast<std::uint8_t>(hexbyte(h.c_str() + i));
    return n;
}
// writes <dir>/<TITLE>.pct (the PS Play cheat engine's table); none enabled -> the table is removed. Returns the patches.
// v1.005: one table per game for the engine (<TITLE>.pct), built from two sources PS Play keeps next to it:
// <TITLE>.cheats.pcs and <TITLE>.patches.pcs (same binary layout; the engine only reads *.pct). Cheats and XML game
// patches are turned on and off independently; every write rebuilds <TITLE>.pct from both.
inline int pct_write_file(const std::string &path, const std::vector<PctPatch> &patches, const std::string &title_id)
{
    // v1.005: the engine reads PACKED records (144 bytes: module@0 len@2 offset@4 on@12 off_len@76 pad@78 off@80).
    // fwrite(&PctPatch) wrote the compiler's padded struct (152 bytes, offset@8): every cheat landed at a wrong address.
    // Records are now serialised field by field, little-endian, exactly as the engine expects.
    FILE *o = std::fopen(path.c_str(), "wb");
    if (!o) return -1;
    struct { char magic[4]; std::uint32_t version; char title[16]; std::uint32_t count; } hdr{{'P','P','C','T'}, 2, {}, static_cast<std::uint32_t>(patches.size())};
    std::snprintf(hdr.title, sizeof hdr.title, "%s", title_id.c_str());
    std::fwrite(&hdr, sizeof hdr, 1, o);
    static_assert(sizeof hdr == 28, "the .pct header is 28 bytes");
    for (const auto &p : patches)
    {
        std::uint8_t r[144] = {};
        std::memcpy(r + 0, &p.module, 2); std::memcpy(r + 2, &p.len, 2); std::memcpy(r + 4, &p.offset, 8);
        std::memcpy(r + 12, p.on, 64); std::memcpy(r + 76, &p.off_len, 2); std::memcpy(r + 80, p.off, 64);
        std::fwrite(r, sizeof r, 1, o);
    }
    const bool ok = std::fclose(o) == 0;
    return ok ? static_cast<int>(patches.size()) : -1;
}
inline std::vector<PctPatch> pct_read_file(const std::string &path)   // packed (144-byte) records only
{
    std::vector<PctPatch> v;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return v;
    std::uint8_t h[28];
    if (std::fread(h, 1, 28, f) == 28 && !std::memcmp(h, "PPCT", 4))
    {
        std::uint32_t n; std::memcpy(&n, h + 24, 4);
        std::uint8_t r[144];
        for (std::uint32_t i = 0; i < n && i < 4096 && std::fread(r, 1, 144, f) == 144; ++i)
        {
            PctPatch p{};
            std::memcpy(&p.module, r + 0, 2); std::memcpy(&p.len, r + 2, 2); std::memcpy(&p.offset, r + 4, 8);
            std::memcpy(p.on, r + 12, 64); std::memcpy(&p.off_len, r + 76, 2); std::memcpy(p.off, r + 80, 64);
            v.push_back(p);
        }
    }
    std::fclose(f);
    return v;
}
inline int pct_write(const std::vector<PctPatch> &patches, const std::string &title_id, const std::string &out_dir, const char *role = "cheats")
{
    ::mkdir(out_dir.c_str(), 0777);
    const std::string outp = out_dir + "/" + title_id + ".pct";
    const bool is_patches = std::strcmp(role, "patches") == 0;
    const std::string mine = out_dir + "/" + title_id + (is_patches ? ".patches.pcs" : ".cheats.pcs");
    const std::string other = out_dir + "/" + title_id + (is_patches ? ".cheats.pcs" : ".patches.pcs");
    // migration: a table written before the sources existed holds cheats only - keep them when patches come first
    if (is_patches && ::access(other.c_str(), F_OK) != 0 && ::access(mine.c_str(), F_OK) != 0 && ::access(outp.c_str(), F_OK) == 0)
    {
        const std::vector<PctPatch> legacy = pct_read_file(outp);
        if (!legacy.empty()) pct_write_file(other, legacy, title_id);
    }
    if (patches.empty()) ::unlink(mine.c_str());
    else if (pct_write_file(mine, patches, title_id) < 0) return -1;
    std::vector<PctPatch> all = patches;
    const std::vector<PctPatch> rest = pct_read_file(other);
    all.insert(all.end(), rest.begin(), rest.end());
    if (all.empty()) { ::unlink(outp.c_str()); return 0; }
    const int w = pct_write_file(outp, all, title_id);
    return w < 0 ? -1 : static_cast<int>(patches.size());
}
// v9.94: SHN / MC4 cheats. Both are the same "Trainer" XML; MC4 is that XML Base64-encoded and AES-256-CBC encrypted with
// a fixed key and IV (as OnionHEN's mc4_cheat_parser.cpp, GPL-3.0-or-later, decrypts them).
inline std::string cheat_load_xml(const std::string &path, const std::string &format)
{
    std::string body;
    if (FILE *f = std::fopen(path.c_str(), "rb"))
    {
        char buf[8192];
        std::size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && body.size() < (8u << 20)) body.append(buf, n);
        std::fclose(f);
    }
    if (format != "mc4") return body;
    std::string b64;
    for (char c : body) if (!std::isspace(static_cast<unsigned char>(c))) b64 += c;
    std::size_t blen = 0;
    mbedtls_base64_decode(nullptr, 0, &blen, reinterpret_cast<const unsigned char *>(b64.data()), b64.size());
    std::vector<unsigned char> bin(blen + 16);
    if (mbedtls_base64_decode(bin.data(), bin.size(), &blen, reinterpret_cast<const unsigned char *>(b64.data()), b64.size()) != 0 || blen == 0 || blen % 16)
        return std::string();
    static const unsigned char kKey[33] = "304c6528f659c766110239a51cl5dd9c";
    unsigned char iv[17] = "u@}kzW2u[u(8DWar";
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    mbedtls_aes_setkey_dec(&ctx, kKey, 256);
    std::vector<unsigned char> out(blen);
    const int rc = mbedtls_aes_crypt_cbc(&ctx, MBEDTLS_AES_DECRYPT, blen, iv, bin.data(), out.data());
    mbedtls_aes_free(&ctx);
    if (rc != 0) return std::string();
    std::size_t len = blen;
    if (len && out[len - 1] >= 1 && out[len - 1] <= 16) len -= out[len - 1]; // PKCS#7 padding
    return std::string(reinterpret_cast<char *>(out.data()), len);
}
inline std::string xml_attr(const std::string &x, std::size_t from, const char *attr)
{
    const std::string k = std::string(attr) + "=\"";
    const std::size_t a = x.find(k, from);
    const std::size_t tag_end = x.find('>', from);
    if (a == std::string::npos || (tag_end != std::string::npos && a > tag_end)) return std::string();
    const std::size_t b = x.find('"', a + k.size());
    return b == std::string::npos ? std::string() : x.substr(a + k.size(), b - a - k.size());
}
inline std::string xml_tag(const std::string &x, std::size_t from, std::size_t to, const char *tag)
{
    const std::string o = std::string("<") + tag + ">", c = std::string("</") + tag + ">";
    const std::size_t a = x.find(o, from);
    if (a == std::string::npos || a >= to) return std::string();
    const std::size_t b = x.find(c, a);
    if (b == std::string::npos || b > to) return std::string();
    std::string v = x.substr(a + o.size(), b - a - o.size());
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(0, 1);
    return v;
}
inline std::vector<std::string> cheat_xml_names(const std::string &x)
{
    std::vector<std::string> v;
    std::size_t p = 0;
    while ((p = x.find("<Cheat ", p)) != std::string::npos) { const std::string n = xml_attr(x, p, "Text"); if (!n.empty()) v.push_back(n); p += 7; }
    return v;
}
inline std::string cheat_xml_version(const std::string &x) // the game version the cheats were made for
{
    const std::size_t p = x.find("<Trainer");
    return p == std::string::npos ? std::string() : xml_attr(x, p, "Version");
}
inline int cheats_xml_to_pct(const std::string &x, const std::string &title_id, const std::vector<std::string> &wanted, const std::string &out_dir)
{
    std::vector<PctPatch> patches;
    std::size_t p = 0;
    while ((p = x.find("<Cheat ", p)) != std::string::npos)
    {
        const std::size_t end = x.find("</Cheat>", p);
        if (end == std::string::npos) break;
        const std::string name = xml_attr(x, p, "Text");
        bool want = false;
        for (const auto &w : wanted) if (w == name) want = true;
        if (want)
        {
            std::size_t l = p;
            while ((l = x.find("<Cheatline>", l)) != std::string::npos && l < end)
            {
                const std::size_t le = x.find("</Cheatline>", l);
                if (le == std::string::npos || le > end) break;
                const std::string off = xml_tag(x, l, le, "Offset"), on = xml_tag(x, l, le, "ValueOn"), abs = xml_tag(x, l, le, "Absolute");
                const std::string orig = xml_tag(x, l, le, "ValueOff"); // v1.004
                if (!off.empty() && !on.empty())
                {
                    PctPatch pp{};
                    pp.module = (abs == "1" || abs == "true" || abs == "True") ? 0xFFFF : 0;
                    pp.offset = std::strtoull(off.c_str(), nullptr, 16);
                    int nb = 0;
                    for (std::size_t i = 0; i + 1 < on.size() && nb < 64;)
                    {
                        if (!std::isxdigit(static_cast<unsigned char>(on[i]))) { ++i; continue; }
                        pp.on[nb++] = static_cast<std::uint8_t>(hexbyte(on.c_str() + i));
                        i += 2;
                    }
                    pp.len = static_cast<std::uint16_t>(nb);
                    int ob = 0;
                    for (std::size_t i = 0; i + 1 < orig.size() && ob < 64;)
                    {
                        if (!std::isxdigit(static_cast<unsigned char>(orig[i]))) { ++i; continue; }
                        pp.off[ob++] = static_cast<std::uint8_t>(hexbyte(orig.c_str() + i));
                        i += 2;
                    }
                    pp.off_len = static_cast<std::uint16_t>(ob);
                    if (nb > 0) patches.push_back(pp);
                }
                l = le;
            }
        }
        p = end;
    }
    return pct_write(patches, title_id, out_dir);
}
// mods_wanted: the cheat names to enable; writes <dir>/<TITLE>.pct. Returns the number of patches written (-1 on error).
inline int cheats_json_to_pct(const std::string &json_path, const std::string &title_id,
                              const std::vector<std::string> &mods_wanted, const std::string &out_dir)
{
    FILE *f = std::fopen(json_path.c_str(), "rb");
    if (!f) return -1;
    std::string body;
    char buf[8192];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && body.size() < (8u << 20)) body.append(buf, n);
    std::fclose(f);
    cJSON *root = cJSON_Parse(body.c_str());
    if (!root) return -1;
    std::vector<PctPatch> patches;
    const cJSON *mods = cJSON_GetObjectItemCaseSensitive(root, "mods");
    for (int i = 0; cJSON_IsArray(mods) && i < cJSON_GetArraySize(mods); ++i)
    {
        const cJSON *mod = cJSON_GetArrayItem(mods, i);
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive(mod, "name");
        if (!cJSON_IsString(nm)) continue;
        bool want = mods_wanted.empty();
        for (const auto &w : mods_wanted) if (w == nm->valuestring) want = true;
        if (!want) continue;
        const cJSON *mem = cJSON_GetObjectItemCaseSensitive(mod, "memory");
        for (int j = 0; cJSON_IsArray(mem) && j < cJSON_GetArraySize(mem); ++j)
        {
            const cJSON *m = cJSON_GetArrayItem(mem, j);
            const cJSON *off = cJSON_GetObjectItemCaseSensitive(m, "offset");
            const cJSON *on = cJSON_GetObjectItemCaseSensitive(m, "on");
            if (!cJSON_IsString(off) || !cJSON_IsString(on)) continue;
            PctPatch p{};
            // v9.90: "absolute": true -> module 0xFFFF (the engine writes at the raw offset); otherwise module 0 (the
            // game's eboot) + offset. (Named modules are rare in the common JSON cheats and fall back to the eboot.)
            const cJSON *abs = cJSON_GetObjectItemCaseSensitive(m, "absolute");
            p.module = (cJSON_IsBool(abs) && cJSON_IsTrue(abs)) ? 0xFFFF : 0;
            p.offset = std::strtoull(off->valuestring, nullptr, 16);
            p.len = static_cast<std::uint16_t>(hex_bytes(on->valuestring, p.on, 64));
            if (p.len == 0) continue;
            const cJSON *ov = cJSON_GetObjectItemCaseSensitive(m, "off"); // v1.004: the original bytes
            if (cJSON_IsString(ov)) p.off_len = static_cast<std::uint16_t>(hex_bytes(ov->valuestring, p.off, 64));
            patches.push_back(p);
        }
    }
    cJSON_Delete(root);
    return pct_write(patches, title_id, out_dir);

}

// ------------------------------------------------------------------ v1.005: XML game patches (PS-Game-Patch format)
// Files from the folders the other tools use (PS Play's own first). A file is for a game when its name starts with the
// title ID or the title ID appears in it (the PS-Game-Patch repo names files after the game and lists the IDs inside).
// Entries are resolved by pp_game_patch_apply (ps5upload's rules, patterns searched in the game's eboot file) and go to
// the engine as the "patches" source of <TITLE>.pct, independent from the cheats.
inline const std::vector<std::string> &gpatch_dirs()
{
    static const std::vector<std::string> d = {"/data/ps_play/patches/xml", "/data/GoldHEN/patches/xml", "/data/etaHEN/patches/xml",
        "/data/cheatrunner/patches/xml_prospero", "/data/cheatrunner/patches/xml", "/data/elf-arsenal/patches/xml", "/data/ps5upload/cheats/xml"};
    return d;
}
inline std::string gpatch_load(const std::string &path)   // the XML with comments blanked ("" if unreadable / > 8 MB)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    std::string x;
    std::fseek(f, 0, SEEK_END); const long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
    if (n > 0 && n < (8L << 20)) { x.resize(static_cast<std::size_t>(n)); if (std::fread(&x[0], 1, x.size(), f) != x.size()) x.clear(); }
    std::fclose(f);
    if (!x.empty()) gp_strip_comments(&x[0]);
    return x;
}
inline std::vector<CheatFile> patch_files(const std::string &tid)
{
    std::vector<CheatFile> out;
    std::string up = tid; for (char &c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (const auto &d : gpatch_dirs())
    {
        DIR *dir = ::opendir(d.c_str());
        if (!dir) continue;
        while (const dirent *e = ::readdir(dir))
        {
            std::string n = e->d_name;
            if (n.size() < 5) continue;
            std::string low = n; for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (low.compare(low.size() - 4, 4, ".xml") != 0) continue;
            std::string nup = n; for (char &c : nup) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            const std::string full = d + "/" + n;
            bool mine = nup.rfind(up, 0) == 0;
            if (!mine) { const std::string x = gpatch_load(full); mine = !x.empty() && x.find(up) != std::string::npos; }
            if (mine) out.push_back(CheatFile{full, "", "gpatch", ""});   // b98: no database (zip) for a patch file
        }
        ::closedir(dir);
    }
    return out;
}
struct GPatchEntry { std::string name, why; int index; };   // why empty: usable for this game version
inline std::vector<GPatchEntry> gpatch_entries(const std::string &xml, const std::string &content_ver)
{
    std::vector<GPatchEntry> v;
    const int n = gp_count(xml.c_str());
    for (int i = 0; i < n; ++i)
    {
        gp_meta_t m;
        if (gp_meta(xml.c_str(), i, &m) != 0) continue;
        char why[200] = "";
        pp_gp_applicable(xml.c_str(), i, content_ver.c_str(), "", why, sizeof why);
        std::string name = m.name[0] ? m.name : (m.title[0] ? m.title : "patch");
        if (m.author[0]) name += std::string("  (") + m.author + ")";
        v.push_back(GPatchEntry{name, why, i});
    }
    return v;
}
inline std::string game_eboot(const std::string &tid)   // the executable that runs: the update's first
{
    for (const std::string &p : {"/user/patch/" + tid + "/eboot.bin", "/user/app/" + tid + "/eboot.bin", "/system_ex/app/" + tid + "/eboot.bin"})
    {
        FILE *f = std::fopen(p.c_str(), "rb");
        if (!f) continue;
        unsigned char m[4] = {0}; const bool ok = std::fread(m, 1, 4, f) == 4; std::fclose(f);
        if (ok && (!std::memcmp(m, "\x7F" "ELF", 4) || !std::memcmp(m, "\x4F\x15\x3D\x1D", 4) || !std::memcmp(m, "\x54\x14\xF5\xEE", 4))) return p;
    }
    return {};
}
// every enabled entry ("<file>|<index>") -> engine records (module 0, 64-byte pieces) -> the "patches" source.
// Returns the record count (0 = all off), or -1; `failed` gets the entries refused and why.
inline int gpatch_to_pct(const std::vector<std::string> &enabled, const std::string &tid, const std::string &content_ver,
                         const std::string &out_dir, std::string &failed)
{
    std::vector<PctPatch> recs;
    const std::string eboot = game_eboot(tid);
    for (const auto &key : enabled)
    {
        const std::size_t bar = key.rfind('|');
        if (bar == std::string::npos) continue;
        const std::string file = key.substr(0, bar);
        const int idx = std::atoi(key.c_str() + bar + 1);
        const std::string xml = gpatch_load(file);
        char err[256] = "";
        pp_gp_rec *r = nullptr;
        const int n = xml.empty() ? -1 : eboot.empty() ? -2 : pp_gp_resolve(xml.c_str(), idx, eboot.c_str(), content_ver.c_str(), "", &r, err, sizeof err);
        if (n <= 0)
        {
            failed += (failed.empty() ? "" : "; ") + std::string(n == -2 ? "the game's executable was not found" : xml.empty() ? "unreadable patch file" : err);
            std::free(r);
            continue;
        }
        for (int i = 0; i < n; ++i)
            for (int at = 0; at < r[i].len; at += 64)   // the engine writes up to 64 bytes per record
            {
                PctPatch p{};
                p.module = 0; p.offset = r[i].off + static_cast<std::uint64_t>(at);
                p.len = static_cast<std::uint16_t>(std::min(64, r[i].len - at));
                std::memcpy(p.on, r[i].v + at, p.len);
                recs.push_back(p);
            }
        std::free(r);
    }
    const int w = pct_write(recs, tid, out_dir, "patches");
    return w < 0 ? -1 : static_cast<int>(recs.size());
}

} // namespace gt
} // namespace psplay
