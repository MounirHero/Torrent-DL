// Host test: PS Play's publisher (src/psplay/pw_publish.hpp) against prospero-win's own admission code.
// Build (see BUILD_IN_CHAT.md): prospero-win's native verifier in C + this file in C++.
#include "../../src/psplay/pw_publish.hpp"
extern "C" {
#include "native/pw_title_publication_native.h"
#include "src/pw_title_publication.h"
}
#include <cstdlib>
#include <cstdio>

static int fails = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); ++fails; } } while (0)

static int lock_ok(void *, int) { return 0; }

static int admit(const pwpub::Plan &p, std::string *why)
{
    std::string desc;
    pwpub::read_file(p.host_root + p.title_dir() + "/game-launch.json", &desc);
    PwTitlePublicationDescriptor before;
    char err[256] = {0};
    if (pw_title_publication_descriptor_parse((const uint8_t *)desc.data(), desc.size(), p.title_id.c_str(), &before, err, sizeof err) != PW_OK)
    { *why = std::string("descriptor: ") + err; return -1; }
    PwTitlePublicationPlatform platform{};
    platform.host_root = p.host_root.c_str();
    platform.owner_uid = (uint32_t)geteuid();
    platform.try_lock_shared = lock_ok;
    PwTitlePublicationLease lease;
    pw_title_publication_lease_init(&lease);
    const int r = pw_title_publication_open(&before, &platform, &lease, err, sizeof err);
    *why = err;
    pw_title_publication_close(&lease);
    return r;
}

int main(int argc, char **argv)
{
    const char *kit = argc > 1 ? argv[1] : "/home/claude/pw/kit/playden-kit-0.11/hl2-fw1360-dev1";
    char tmpl[] = "/tmp/psplay-pwpub.XXXXXX";
    const std::string root = mkdtemp(tmpl);
    // the console layout under root: the kit (symlinked in), a game folder with an exe
    std::system(("mkdir -p '" + root + "/data/playden/kits' '" + root + "/data/games/My Tool'").c_str());
    std::system(("ln -s '" + std::string(kit) + "' '" + root + "/data/playden/kits/hl2-fw1360-dev1'").c_str());
    pwpub::write_file(root + "/data/games/My Tool/tool.exe", "MZ fake", 0644, -1, nullptr);

    pwpub::Plan p;
    p.host_root = root;
    p.kit_root = "/data/playden/kits/hl2-fw1360-dev1";
    p.variant = "titles/any-title-4a1aa7a";
    p.kit_id = "hl2-fw1360-dev1";
    p.title_id = "FAKE78900";
    p.install_id = "psplay-fake78900";
    p.name = "My \"Tool\"";
    p.exe = "/data/games/My Tool/tool.exe";
    p.arguments = "-windowed";
    p.app_id = 990078900;
    std::string err;
    std::uint64_t last = 0;
    auto prog = [&](std::uint64_t n) { last = n; return true; };

    CHECK(pwpub::write_title(p, prog, &err));
    if (!err.empty()) std::fprintf(stderr, "title: %s\n", err.c_str());
    std::printf("title copied: %.1f MB\n", last / 1048576.0);
    CHECK(pwpub::write_bottle(p, prog, &err));
    std::printf("bottle copied: %.1f MB\n", last / 1048576.0);
    CHECK(pwpub::write_publication(p, &err));
    if (!err.empty()) std::fprintf(stderr, "publication: %s\n", err.c_str());

    std::string why;
    int r = admit(p, &why);
    std::printf("admission (fresh): %d %s\n", r, why.c_str());
    CHECK(r == PW_OK);

    // republish with a change: still admitted
    p.revision = 2; p.graphics = "dxvk"; p.arguments.clear();
    CHECK(pwpub::write_publication(p, &err));
    r = admit(p, &why);
    std::printf("admission (revision 2, dxvk, no arguments): %d %s\n", r, why.c_str());
    CHECK(r == PW_OK);

    // a dxvk.conf in the game folder is hashed in
    pwpub::write_file(root + "/data/games/My Tool/dxvk.conf", "dxgi.maxFrameLatency = 1\n", 0644, -1, nullptr);
    p.revision = 3;
    CHECK(pwpub::write_publication(p, &err));
    r = admit(p, &why);
    std::printf("admission (with dxvk.conf): %d %s\n", r, why.c_str());
    CHECK(r == PW_OK);

    // tampering is refused: the guard is really checking
    pwpub::write_file(root + p.data_root() + "/library/profiles/" + p.profile_id() + ".profile", "[application]\nid = x\n", 0600, -1, nullptr);
    r = admit(p, &why);
    std::printf("admission (tampered profile, must refuse): %d %s\n", r, why.c_str());
    CHECK(r != PW_OK);

    // param.json names the new title
    std::string param;
    pwpub::read_file(root + p.title_dir() + "/sce_sys/param.json", &param);
    CHECK(param.find("\"titleId\": \"FAKE78900\"") != std::string::npos);
    CHECK(param.find("PSPLAYWIN") != std::string::npos);
    CHECK(param.find("FAKE78000") == std::string::npos);
    struct stat st{};
    CHECK(::stat((root + p.title_dir() + "/eboot.bin").c_str(), &st) == 0);
    CHECK(::stat((root + p.title_dir() + "/win/wine").c_str(), &st) == 0);

    // the allow-list keeps other titles
    std::system(("mkdir -p '" + root + "/data/playden/title-rule'").c_str());
    pwpub::write_file(root + "/data/playden/title-rule/allow-list", "FAKE78001\n", 0644, -1, nullptr);
    CHECK(pwpub::allow_list_update(root, "FAKE78900", true, &err));
    std::string al;
    pwpub::read_file(root + "/data/playden/title-rule/allow-list", &al);
    CHECK(al == "FAKE78001\nFAKE78900\n");
    CHECK(pwpub::allow_list_update(root, "FAKE78900", false, &err));
    pwpub::read_file(root + "/data/playden/title-rule/allow-list", &al);
    CHECK(al == "FAKE78001\n");

    std::system(("rm -rf '" + root + p.title_dir() + "' '" + root + p.data_root() + "'").c_str());
    // a multi-file program: the folder is the root, the .exe in a subfolder
    std::system(("mkdir -p '" + root + "/data/games/Big Game/bin/x64' '" + root + "/data/games/Big Game/data'").c_str());
    pwpub::write_file(root + "/data/games/Big Game/bin/x64/game.exe", "MZ", 0644, -1, nullptr);
    pwpub::write_file(root + "/data/games/Big Game/unins000.exe", "MZ", 0644, -1, nullptr);
    pwpub::write_file(root + "/data/games/Big Game/data/a.pak", "x", 0644, -1, nullptr);
    const auto exes = pwpub::find_exes(root + "/data/games/Big Game");
    CHECK(exes.size() == 2 && exes[0].find("game.exe") != std::string::npos);
    pwpub::Plan q = p;
    q.title_id = "FAKE78901"; q.install_id = "psplay-fake78901"; q.name = "Big Game";
    q.root = "/data/games/Big Game"; q.exe = "/data/games/Big Game/bin/x64/game.exe"; q.revision = 1; q.graphics = "auto";
    CHECK(pwpub::plan_paths_ok(q, &err));
    { const bool t1 = pwpub::write_title(q, prog, &err); if (!t1) std::fprintf(stderr, "title: %s\n", err.c_str());
      const bool t2 = t1 && pwpub::write_bottle(q, prog, &err); if (t1 && !t2) std::fprintf(stderr, "bottle: %s\n", err.c_str());
      const bool t3 = t2 && pwpub::write_publication(q, &err); if (t2 && !t3) std::fprintf(stderr, "pub: %s\n", err.c_str()); CHECK(t3); }
    r = admit(q, &why);
    std::printf("admission (folder program, exe in bin/x64): %d %s\n", r, why.c_str());
    CHECK(r == PW_OK);
    pwpub::Plan bad = q; bad.exe = "/data/other/x.exe";
    CHECK(!pwpub::plan_paths_ok(bad, &err));
    bad = q; bad.root = "/data/playden/games"; bad.exe = "/data/playden/games/x.exe";
    CHECK(!pwpub::plan_paths_ok(bad, &err));

    std::system(("rm -rf '" + root + "'").c_str());
    std::printf(fails ? "test_pw_publish: %d FAILED\n" : "test_pw_publish: passed\n", fails);
    return fails ? 1 : 0;
}
