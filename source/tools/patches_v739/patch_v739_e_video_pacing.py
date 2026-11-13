# v7.39: video - stutter
# L'orologio di riproduzione (dall'audio) avanzava a gradini: il mixer preleva l'audio a
# blocchi di 20-40 ms, e "campioni in coda" scende a scatti. Un fotogramma a 24 fps dura 42 ms:
# con gradini cosi' i fotogrammi uscivano a intervalli irregolari, a coppie o scartati come
# "in ritardo". Inoltre la coda dei fotogrammi convertiti era di soli 3.
#  - orologio levigato per la presentazione: avanza col tempo reale e si riallinea all'audio
#    del 2% dell'errore a ogni lettura; salto immediato oltre 80 ms (seek, interruzioni)
#  - coda dei fotogrammi convertiti: 6
#  - log [video] ogni ~10 s di riproduzione: fotogrammi mostrati, scartati in ritardo, coda
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

p = 'src/psplay/video_engine_ps5.hpp'
s = load(p)
s = rep(s, '''    static constexpr std::size_t kMaxFrames = 3;        // fotogrammi convertiti in coda''',
        '''    static constexpr std::size_t kMaxFrames = 6;        // fotogrammi convertiti in coda (v7.39: era 3)''')
s = rep(s, '''        const double clk = clock_locked();
        bool take = false;''', '''        const double clk = clock_smooth_locked(); // v7.39: orologio levigato
        bool take = false;''')
s = rep(s, '''        Frame f = fq_.front();
        fq_.pop_front();
        presented_any_ = true;''', '''        Frame f = fq_.front();
        fq_.pop_front();
        presented_any_ = true;
        if (++shown_n_ % 240 == 0) // v7.39: statistiche (~10 s a 24 fps)
            PPL_I("video", "riproduzione: %llu fotogrammi mostrati, %llu scartati in ritardo, coda %zu",
                  static_cast<unsigned long long>(shown_n_), static_cast<unsigned long long>(late_drops_.load()),
                  fq_.size());''')
s = rep(s, '''    double clock_locked() const
    {''', '''    // v7.39: orologio per la presentazione dei fotogrammi, levigato tra i gradini dell'audio
    double clock_smooth_locked() const
    {
        const double raw = clock_locked();
        const auto now = std::chrono::steady_clock::now();
        if (raw < 0.0 || paused_)
        {
            sm_valid_ = false;
            return raw;
        }
        if (!sm_valid_)
        {
            sm_valid_ = true;
            sm_clk_ = raw;
            sm_t_ = now;
            return raw;
        }
        const double dt = std::chrono::duration<double>(now - sm_t_).count();
        const double pred = sm_clk_ + dt * (speed_applied_ > 0 ? speed_applied_ : 1.0);
        const double err = raw - pred;
        sm_t_ = now;
        sm_clk_ = (err > 0.08 || err < -0.08) ? raw : pred + err * 0.02;
        return sm_clk_;
    }

    double clock_locked() const
    {''')
s = rep(s, '''    std::atomic<unsigned long long> late_drops_{0};''', '''    std::atomic<unsigned long long> late_drops_{0};
    // v7.39: orologio levigato (usato solo da grab_video, sotto fq_mu_) e statistiche
    mutable bool sm_valid_ = false;
    mutable double sm_clk_ = 0.0;
    mutable std::chrono::steady_clock::time_point sm_t_{};
    unsigned long long shown_n_ = 0;''')
save(p, s)
print('patch_v739_e_video_pacing: ok')
