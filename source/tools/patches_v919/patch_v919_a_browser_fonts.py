# v9.19 (a): Browser "Unable to initialise the font system" - the real cause, proven by the v9.14 probe on the console
#  plus NetSurf's source: probe 3 found DejaVuSans.ttf and probe 5 opened it with FreeType (code 0), but our Choices
#  sets fb_face_sans_serif:DejaVuSans.ttf and fb_new_face() (font_freetype.c) uses an option value AS THE PATH
#  (strdup(option)); it searches the resource folders only when the option is unset. A bare name = not found.
#  Fix: Choices without fb_face_* lines (NetSurf then finds the compiled-in DejaVu names in the resource folders).
#  PS Play writes that Choices (and a copy of Messages: gzopen on /app0 failed with errno 2, probe 4) into
#  /data/ps_play/browser/res - NetSurf's first resource folder - every time the browser starts, so it applies whatever
#  the install method keeps in /app0. Also: "-v" removed (NetSurf: "invalid option -- v", "unable to process command
#  line"); the v9.13 asset copy is dropped - its list was named manifest.txt, a name the build leaves out of the
#  package (assets/manifest.txt is its own list), and the probe shows NetSurf reads /app0 fine anyway.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
CHOICES = ('homepage_url:https://html.duckduckgo.com/html/\nenable_javascript:0\ncookie_file:/data/ps_play/browser/Cookies\n'
           'cookie_jar:/data/ps_play/browser/Cookies\nfb_toolbar_size:36\nfb_furniture_size:20\n')
for rel in (os.path.join(HERE, '../netsurf/browser_assets/res/Choices'), os.path.join(ROOT, 'assets/browser/res/Choices')):
    if os.path.isdir(os.path.dirname(rel)):
        io.open(rel, 'w', encoding='utf-8', newline='\n').write(CHOICES)
mf = os.path.join(ROOT, 'assets/browser/manifest.txt')
if os.path.exists(mf):
    os.remove(mf)
p = load('src/concepts/psplay.cpp')
cpp_choices = ''.join('"%s\\n"\n                                 ' % l for l in CHOICES.strip('\n').split('\n')).rstrip()
p = rep(p, '''    static void *ns_thread_main(void *)
    { // v9.14: -v = NetSurf's detailed log into netsurf.log''', '''    // v9.19: NetSurf's settings and messages in its first resource folder (/data/ps_play/browser/res). Choices has
    // no fb_face_* lines: NetSurf would use those values as the font PATH and fail ("Unable to initialise the font
    // system"); without them it finds the DejaVu fonts in the resource folders.
    static void ns_write_config()
    {
        const std::string res = std::string(psplay::dp("/data/ps_play/browser")) + "/res";
        ::mkdir(psplay::dp("/data/ps_play/browser"), 0777);
        ::mkdir(res.c_str(), 0777);
        if (FILE *f = std::fopen((res + "/Choices").c_str(), "wb"))
        {
            std::fputs(''' + cpp_choices + ''', f);
            std::fclose(f);
        }
        const std::string msg = res + "/Messages";
        struct stat ms;
        if (::stat(msg.c_str(), &ms) != 0 || ms.st_size == 0)
            for (const char *src : {"/app0/assets/browser/res/en/Messages", "/app0/assets/browser/res/Messages"})
                if (FILE *in = std::fopen(src, "rb"))
                {
                    std::vector<char> b;
                    char t[16384];
                    std::size_t n;
                    while ((n = std::fread(t, 1, sizeof t, in)) > 0) b.insert(b.end(), t, t + n);
                    std::fclose(in);
                    if (FILE *o = std::fopen(msg.c_str(), "wb")) { std::fwrite(b.data(), 1, b.size(), o); std::fclose(o); }
                    break;
                }
        PPL_I("browser", "config: Choices and Messages in %s", res.c_str());
    }
    static void *ns_thread_main(void *)
    {''')
p = rep(p, '''        static char a0[] = "nsfb", a1[] = "-f", a2[] = "psplay", a3[] = "-w", a4[] = "1280", a5[] = "-h", a6[] = "720",
                    a7[] = "-v";
        char *argv[] = {a0, a1, a2, a3, a4, a5, a6, a7, nullptr};''', '''        static char a0[] = "nsfb", a1[] = "-f", a2[] = "psplay", a3[] = "-w", a4[] = "1280", a5[] = "-h", a6[] = "720";
        char *argv[] = {a0, a1, a2, a3, a4, a5, a6, nullptr}; // v9.19: no "-v" (NetSurf refused it)''')
p = rep(p, '''        ns_stage_assets(); // v9.13
        psplay::ns_probe(''', '''        ns_write_config(); // v9.19 (replaces the v9.13 asset copy)
        psplay::ns_probe(''')
p = rep(p, '''        netsurf_fb_main(8, argv);''', '''        netsurf_fb_main(7, argv);''')
save('src/concepts/psplay.cpp', p)
print('patch_v919_a_browser_fonts: ok')
