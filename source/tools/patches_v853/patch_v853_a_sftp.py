# v8.53 (a): seedbox / server folders over SFTP (libssh2, prebuilt in PacBrew, OpenSSL backend)
#  - The network-folder form gets a fourth type, SFTP: Address, Port (empty = 22), Folder
#    (optional: empty = your home folder; "/path" = absolute; "Download" = inside your home),
#    User (needed) and Password.
#  - src/ppcore/pp_sftp.c: list / size / ranged send; paths follow the curl convention
#    (sftp://host/abs, sftp://host/~/in-home).
#  - WebUI route /sftp?url=... (with Range, seekable); the player uses it for SFTP files.
#  - The server's host key is not checked (no known_hosts on the console); traffic is encrypted.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
for f in ('pp_sftp.c', 'pp_sftp.h'):
    shutil.copyfile(os.path.join(HERE, 'files', f), os.path.join(ROOT, 'src/ppcore', f))
m = load('Makefile')
m = rep(m, '''\t$(PACBREW_SYSROOT)/lib/libsmb2.a $(PACBREW_SYSROOT)/lib/libnfs.a \\''',
        '''\t$(PACBREW_SYSROOT)/lib/libsmb2.a $(PACBREW_SYSROOT)/lib/libnfs.a $(PACBREW_SYSROOT)/lib/libssh2.a \\''')
save('Makefile', m)
w = load('src/ppcore/pp_webui.c')
w = rep(w, '''    if (strcmp(path, "/nfs") == 0 && !is_post && !is_put) { /* v8.52: NFS file with Range */''', '''    if (strcmp(path, "/sftp") == 0 && !is_post && !is_put) { /* v8.53: SFTP file with Range */
        char su[1200] = {0};
        if (!query || !query_param(query, "url", su, sizeof(su)) || strncmp(su, "sftp://", 7) != 0) {
            reply(fd, "400 Bad Request", "text/plain", "url\\n"); goto cleanup;
        }
        long long fsz = -1;
        if (pp_sftp_size(su, &fsz) != 0 || fsz < 0) { reply(fd, "404 Not Found", "text/plain", "sftp\\n"); goto cleanup; }
        char rng[96] = {0};
        long long r0 = 0, r1 = fsz - 1;
        int partial = 0;
        if (find_header(req, "range", rng, sizeof(rng)) && strncmp(rng, "bytes=", 6) == 0) {
            char *dash = strchr(rng + 6, '-');
            if (dash) {
                *dash = 0;
                long long a = rng[6] ? atoll(rng + 6) : -1, b = dash[1] ? atoll(dash + 1) : -1;
                if (a < 0 && b > 0) { a = fsz - b; b = fsz - 1; }
                if (b < 0 || b >= fsz) b = fsz - 1;
                if (a >= 0 && a <= b) { r0 = a; r1 = b; partial = 1; }
            }
        }
        char head[512], cr[96] = "";
        if (partial) snprintf(cr, sizeof(cr), "Content-Range: bytes %lld-%lld/%lld\\r\\n", r0, r1, fsz);
        snprintf(head, sizeof(head),
                 "HTTP/1.1 %s\\r\\nContent-Type: %s\\r\\nAccept-Ranges: bytes\\r\\n%s"
                 "Content-Length: %lld\\r\\nAccess-Control-Allow-Origin: *\\r\\nConnection: close\\r\\n\\r\\n",
                 partial ? "206 Partial Content" : "200 OK", webui_mime(su), cr, r1 - r0 + 1);
        send_all(fd, head, strlen(head));
        pp_sftp_send(su, fd, r0, r1);
        goto cleanup;
    }
    if (strcmp(path, "/nfs") == 0 && !is_post && !is_put) { /* v8.52: NFS file with Range */''')
w = rep(w, '#include "pp_nfs.h" /* v8.52 */', '#include "pp_nfs.h" /* v8.52 */\n#include "pp_sftp.h" /* v8.53 */')
save('src/ppcore/pp_webui.c', w)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''    static bool is_smb(const std::string &p) { return p.rfind("smb://", 0) == 0 || p.rfind("ftp://", 0) == 0 || p.rfind("nfs://", 0) == 0; } // v8.51/52: SMB, FTP or NFS''',
        '''    static bool is_smb(const std::string &p) { return p.rfind("smb://", 0) == 0 || p.rfind("ftp://", 0) == 0 || p.rfind("nfs://", 0) == 0 || p.rfind("sftp://", 0) == 0; } // v8.51-53: SMB, FTP, NFS, SFTP
    static bool is_sftp(const std::string &p) { return p.rfind("sftp://", 0) == 0; }''')
s = rep(s, '''        return std::string(u.rfind("ftp://", 0) == 0 ? "FTP: " : u.rfind("nfs://", 0) == 0 ? "NFS: " : "PC: ") + r; // v8.51/52''',
        '''        return std::string(u.rfind("ftp://", 0) == 0 ? "FTP: " : u.rfind("nfs://", 0) == 0 ? "NFS: " : u.rfind("sftp://", 0) == 0 ? "SFTP: " : "PC: ") + r; // v8.51-53''')
s = rep(s, '''        std::string r = u.substr(6);''', '''        std::string r = u.substr(u.find("://") + 3); // v8.53: "sftp://" is 7 long''')
s = rep(s, '''        if (is_ftp(files_cwd_)) pp_ftp_list(files_cwd_.c_str(), js, 256 * 1024); // v8.51''',
        '''        if (is_sftp(files_cwd_)) pp_sftp_list(files_cwd_.c_str(), js, 256 * 1024); // v8.53
        else if (is_ftp(files_cwd_)) pp_ftp_list(files_cwd_.c_str(), js, 256 * 1024); // v8.51''')
s = rep(s, '''                    if (is_nfs(full)) // v8.52: through the Web Panel's /nfs route (root + path inside)''',
        '''                    if (is_sftp(full)) url = "http://127.0.0.1:2124/sftp?url=" + url_enc(full); // v8.53
                    if (is_nfs(full)) // v8.52: through the Web Panel's /nfs route (root + path inside)''')
# form: four types
s = rep(s, '''            nf_type_ = (nf_type_ + (input.nav == Direction::left ? 2 : 1)) % 3; // v8.52: SMB -> FTP -> NFS''',
        '''            nf_type_ = (nf_type_ + (input.nav == Direction::left ? 3 : 1)) % 4; // v8.53: SMB -> FTP -> NFS -> SFTP''')
s = rep(s, '''        std::string folder = nf_folder_;
        for (char &c : folder) if (c == '\\\\') c = '/';
        while (!folder.empty() && folder.front() == '/') folder.erase(0, 1);''', '''        std::string folder = nf_folder_;
        for (char &c : folder) if (c == '\\\\') c = '/';
        const bool sftp_abs = nf_type_ == 3 && !folder.empty() && folder.front() == '/'; // v8.53
        while (!folder.empty() && folder.front() == '/') folder.erase(0, 1);''')
s = rep(s, '''        std::string u = nf_type_ == 1 ? "ftp://" : nf_type_ == 2 ? "nfs://" : "smb://";''',
        '''        std::string u = nf_type_ == 1 ? "ftp://" : nf_type_ == 2 ? "nfs://" : nf_type_ == 3 ? "sftp://" : "smb://";''')
s = rep(s, '''        if (!folder.empty()) u += "/" + folder;
        return u;''', '''        if (nf_type_ == 3 && !sftp_abs) // v8.53: SFTP folder inside the home ("~"), or the home itself
        {
            u += "/~";
            if (!folder.empty()) u += "/" + folder;
            return u;
        }
        if (!folder.empty()) u += "/" + folder;
        return u;''')
s = rep(s, '''        if (nf_type_ == 2 && nf_folder_.empty())''', '''        if (nf_type_ == 3 && nf_user_.empty())
        { fm_flash_ = T("SFTP needs a user", "Per SFTP serve l'utente"); return; }
        if (nf_type_ == 2 && nf_folder_.empty())''')
s = rep(s, '''nf_type_ == 2 ? T("Export (e.g. /volume1/media)", "Export (es. /volume1/media)") : T("Folder (optional)", "Cartella (facoltativa)"),''',
        '''nf_type_ == 2 ? T("Export (e.g. /volume1/media)", "Export (es. /volume1/media)") : nf_type_ == 3 ? T("Folder (empty = home)", "Cartella (vuota = home)") : T("Folder (optional)", "Cartella (facoltativa)"),''')
s = rep(s, '''        const std::string vals[] = {nf_type_ == 0 ? "SMB  (Windows, NAS)" : nf_type_ == 2 ? "NFS  (NAS, Linux)" : "FTP", nf_addr_,
                                    nf_port_.empty() ? std::string(nf_type_ == 0 ? "445" : nf_type_ == 2 ? "2049" : "21") + T("  (default)", "  (predefinita)") : nf_port_,''',
        '''        const std::string vals[] = {nf_type_ == 0 ? "SMB  (Windows, NAS)" : nf_type_ == 2 ? "NFS  (NAS, Linux)" : nf_type_ == 3 ? "SFTP  (seedbox, server)" : "FTP", nf_addr_,
                                    nf_port_.empty() ? std::string(nf_type_ == 0 ? "445" : nf_type_ == 2 ? "2049" : nf_type_ == 3 ? "22" : "21") + T("  (default)", "  (predefinita)") : nf_port_,''')
s = rep(s, '''                e.name = T("+ Add a network folder (SMB / FTP / NFS)", "+ Aggiungi cartella di rete (SMB / FTP / NFS)");''',
        '''                e.name = T("+ Add a network folder (SMB / FTP / NFS / SFTP)", "+ Aggiungi cartella di rete (SMB / FTP / NFS / SFTP)");''')
s = s.replace('#include "ppcore/pp_nfs.h" // v8.52', '#include "ppcore/pp_nfs.h" // v8.52\n#include "ppcore/pp_sftp.h" // v8.53', 1)
assert 'pp_sftp.h' in s
save('src/concepts/psplay.cpp', s)
print('patch_v853_a_sftp: ok')
