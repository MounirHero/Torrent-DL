# v8.52 (a): NAS folders over NFS (libnfs, prebuilt in PacBrew)
#  - The network-folder form gets a third type, NFS: Address, Port (empty = 2049) and Export (the
#    NAS folder shared over NFS, e.g. /volume1/media - needed). Type cycles SMB -> FTP -> NFS.
#  - src/ppcore/pp_nfs.c: list / size / ranged send. The saved address is the export; the app
#    passes the path inside it separately, so the export boundary is never guessed.
#  - WebUI route /nfs?root=...&path=... (with Range, seekable); the player uses it for NFS files.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
for f in ('pp_nfs.c', 'pp_nfs.h'):
    shutil.copyfile(os.path.join(HERE, 'files', f), os.path.join(ROOT, 'src/ppcore', f))
m = load('Makefile')
m = rep(m, '''\t$(PACBREW_SYSROOT)/lib/libsmb2.a \\''', '''\t$(PACBREW_SYSROOT)/lib/libsmb2.a $(PACBREW_SYSROOT)/lib/libnfs.a \\''')
save('Makefile', m)
w = load('src/ppcore/pp_webui.c')
w = rep(w, '''    if (strcmp(path, "/smb") == 0 && !is_post && !is_put) {''', '''    if (strcmp(path, "/nfs") == 0 && !is_post && !is_put) { /* v8.52: NFS file with Range */
        char nroot[1024] = {0}, nrel[1024] = {0};
        if (!query || !query_param(query, "root", nroot, sizeof(nroot)) || strncmp(nroot, "nfs://", 6) != 0) {
            reply(fd, "400 Bad Request", "text/plain", "root\\n"); goto cleanup;
        }
        query_param(query, "path", nrel, sizeof(nrel));
        long long fsz = -1;
        if (pp_nfs_size(nroot, nrel, &fsz) != 0 || fsz < 0) { reply(fd, "404 Not Found", "text/plain", "nfs\\n"); goto cleanup; }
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
                 partial ? "206 Partial Content" : "200 OK", webui_mime(nrel), cr, r1 - r0 + 1);
        send_all(fd, head, strlen(head));
        pp_nfs_send(nroot, nrel, fd, r0, r1);
        goto cleanup;
    }
    if (strcmp(path, "/smb") == 0 && !is_post && !is_put) {''')
w = rep(w, '#include "pp_smb.h" /* v8.49 */', '#include "pp_smb.h" /* v8.49 */\n#include "pp_nfs.h" /* v8.52 */')
save('src/ppcore/pp_webui.c', w)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''    static bool is_smb(const std::string &p) { return p.rfind("smb://", 0) == 0 || p.rfind("ftp://", 0) == 0; } // v8.51: SMB or FTP''',
        '''    static bool is_smb(const std::string &p) { return p.rfind("smb://", 0) == 0 || p.rfind("ftp://", 0) == 0 || p.rfind("nfs://", 0) == 0; } // v8.51/52: SMB, FTP or NFS
    static bool is_nfs(const std::string &p) { return p.rfind("nfs://", 0) == 0; }
    // v8.52: the saved NFS root (export) that contains this path - longest match
    std::string nfs_root_of(const std::string &p) const
    {
        std::string best;
        for (const std::string &r : smb_shares())
            if (is_nfs(r) && (p == r || p.rfind(r + "/", 0) == 0) && r.size() > best.size()) best = r;
        return best;
    }''')
s = rep(s, '''        return std::string(u.rfind("ftp://", 0) == 0 ? "FTP: " : "PC: ") + r; // v8.51''',
        '''        return std::string(u.rfind("ftp://", 0) == 0 ? "FTP: " : u.rfind("nfs://", 0) == 0 ? "NFS: " : "PC: ") + r; // v8.51/52''')
s = rep(s, '''        if (is_ftp(files_cwd_)) pp_ftp_list(files_cwd_.c_str(), js, 256 * 1024); // v8.51
        else pp_smb_list(files_cwd_.c_str(), js, 256 * 1024);''', '''        if (is_ftp(files_cwd_)) pp_ftp_list(files_cwd_.c_str(), js, 256 * 1024); // v8.51
        else if (is_nfs(files_cwd_)) // v8.52: path inside the saved export
        {
            const std::string root = nfs_root_of(files_cwd_);
            const std::string rel = root.empty() ? "/" : files_cwd_.size() > root.size() ? files_cwd_.substr(root.size()) : "/";
            pp_nfs_list(root.empty() ? files_cwd_.c_str() : root.c_str(), rel.c_str(), js, 256 * 1024);
        }
        else pp_smb_list(files_cwd_.c_str(), js, 256 * 1024);''')
s = rep(s, '''                    if (is_ftp(full)) // v8.51: FFmpeg reads ftp:// itself (path escaped: spaces in names)''', '''                    if (is_nfs(full)) // v8.52: through the Web Panel's /nfs route (root + path inside)
                    {
                        const std::string root = nfs_root_of(full);
                        url = "http://127.0.0.1:2124/nfs?root=" + url_enc(root) + "&path=" + url_enc(full.substr(root.size()));
                    }
                    if (is_ftp(full)) // v8.51: FFmpeg reads ftp:// itself (path escaped: spaces in names)''')
# form: three types
s = rep(s, '''        if (netform_sel_ == 0 && (input.nav == Direction::left || input.nav == Direction::right || input.is_pressed(Action::confirm)))
        {
            nf_type_ ^= 1;''', '''        if (netform_sel_ == 0 && (input.nav == Direction::left || input.nav == Direction::right || input.is_pressed(Action::confirm)))
        {
            nf_type_ = (nf_type_ + (input.nav == Direction::left ? 2 : 1)) % 3; // v8.52: SMB -> FTP -> NFS''')
s = rep(s, '''        std::string u = nf_type_ == 1 ? "ftp://" : "smb://";''', '''        std::string u = nf_type_ == 1 ? "ftp://" : nf_type_ == 2 ? "nfs://" : "smb://";''')
s = rep(s, '''        if (!nf_user_.empty())
        {
            u += url_enc(nf_user_);''', '''        if (!nf_user_.empty() && nf_type_ != 2) // NFS has no user/password
        {
            u += url_enc(nf_user_);''')
s = rep(s, '''        if (nf_type_ == 0 && nf_folder_.empty())
        { fm_flash_ = T("SMB needs the shared folder's name", "Per SMB serve il nome della cartella condivisa"); return; }''', '''        if (nf_type_ == 0 && nf_folder_.empty())
        { fm_flash_ = T("SMB needs the shared folder's name", "Per SMB serve il nome della cartella condivisa"); return; }
        if (nf_type_ == 2 && nf_folder_.empty())
        { fm_flash_ = T("NFS needs the export (e.g. /volume1/media)", "Per NFS serve l'export (es. /volume1/media)"); return; }''')
s = rep(s, '''                                nf_type_ == 0 ? T("Shared folder", "Cartella condivisa") : T("Folder (optional)", "Cartella (facoltativa)"),''',
        '''                                nf_type_ == 0 ? T("Shared folder", "Cartella condivisa") : nf_type_ == 2 ? T("Export (e.g. /volume1/media)", "Export (es. /volume1/media)") : T("Folder (optional)", "Cartella (facoltativa)"),''')
s = rep(s, '''        const std::string vals[] = {nf_type_ == 0 ? "SMB  (Windows, NAS)" : "FTP", nf_addr_,
                                    nf_port_.empty() ? std::string(nf_type_ == 0 ? "445" : "21") + T("  (default)", "  (predefinita)") : nf_port_,''',
        '''        const std::string vals[] = {nf_type_ == 0 ? "SMB  (Windows, NAS)" : nf_type_ == 2 ? "NFS  (NAS, Linux)" : "FTP", nf_addr_,
                                    nf_port_.empty() ? std::string(nf_type_ == 0 ? "445" : nf_type_ == 2 ? "2049" : "21") + T("  (default)", "  (predefinita)") : nf_port_,''')
s = rep(s, '''                e.name = T("+ Add a network folder (SMB / FTP)", "+ Aggiungi cartella di rete (SMB / FTP)");''',
        '''                e.name = T("+ Add a network folder (SMB / FTP / NFS)", "+ Aggiungi cartella di rete (SMB / FTP / NFS)");''')
s = s.replace('#include "ppcore/pp_ftp.h" // v8.51', '#include "ppcore/pp_ftp.h" // v8.51\n#include "ppcore/pp_nfs.h" // v8.52', 1)
assert 'pp_nfs.h' in s
save('src/concepts/psplay.cpp', s)
sh = load('src/ppcore/ppcore_shims.c')
sh += '''

/* v8.52: needed by libnfs, not provided by any linked library on the PS5. The console has no
 * services or users database, so "not found" is the correct answer for both. */
#include <netdb.h>
#include <pwd.h>
struct servent *getservbyport(int port, const char *proto) { (void)port; (void)proto; return NULL; }
struct passwd *getpwnam(const char *name) { (void)name; return NULL; }
'''
save('src/ppcore/ppcore_shims.c', sh)
print('patch_v852_a_nfs: ok')
