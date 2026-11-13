# v7.8: build host (anteprima PC) di nuovo compilabile + rimozione vecchio crash handler
import io
B='/mnt/agents/work/bbr/ps5-homebrew-ui/src/'
p=B+'psplay/video.hpp'; s=io.open(p,encoding='utf-8').read()
old='''    bool active() const { return false; }
    hui::audio::StreamRing ring_{1u << 17};
  private:
    std::string err_;
};'''
assert s.count(old)==1
s=s.replace(old,'''    bool active() const { return false; }
    // v7.8: stessa API del player PS5 (prima mancavano e la build host falliva)
    void seek_rel(double) {}
    double position() const { return 0.0; }
    double duration() const { return 0.0; }
    const char *codec_v() const { return ""; }
    const char *codec_a() const { return ""; }
    void frame_size(int &w, int &h) { w = 0; h = 0; }
    void set_speed(double) {}
    double speed() const { return 1.0; }
    hui::audio::StreamRing ring_{1u << 17};
  private:
    std::string err_;
};''')
io.open(p,'w',encoding='utf-8').write(s); print('ok video.hpp')

p=B+'concepts/psplay.cpp'; s=io.open(p,encoding='utf-8').read()
a='    static inline std::uint64_t g_text_base = 0;\n'
assert s.count(a)==1
i0=s.index(a)
end='''        ::_Exit(128 + sig);
    }
'''
i1=s.index(end,i0)+len(end)
assert i1-i0<2200, i1-i0
seg=s[i0:i1]
assert seg.count('static void crash_handler')==1
s=s[:i0]+'    // v7.8: crash handler spostato in psplay/plog.cpp (async-signal-safe)\n'+s[i1:]
io.open(p,'w',encoding='utf-8').write(s); print('ok psplay.cpp, rimosse', seg.count('\n'),'righe')
