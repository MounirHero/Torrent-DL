# v8.00 (b): IPTV preview piu' fluido - usa glTexSubImage2D come il player video normale
# Prima l'anteprima IPTV chiamava glTexImage2D ogni frame (rialloca la texture a ogni aggiornamento).
# Ora usa la stessa strategia del player video: alloca una volta, aggiorna con glTexSubImage2D.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                if (video_.grab_video(rgba, vw, vh))
                {
                    if (video_tex_ == 0)
                        glGenTextures(1, &video_tex_);
                    glBindTexture(GL_TEXTURE_2D, video_tex_);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vw, vh, 0, GL_RGBA,
                                 GL_UNSIGNED_BYTE, rgba.data());
                }''',
        '''                if (video_.grab_video(rgba, vw, vh))
                {
                    // v8.00: glTexSubImage2D come il player normale (niente riallocazione)
                    const bool first = (video_tex_ == 0 || iptv_tex_w_ != vw || iptv_tex_h_ != vh);
                    if (first)
                    {
                        if (video_tex_ == 0) glGenTextures(1, &video_tex_);
                        glBindTexture(GL_TEXTURE_2D, video_tex_);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vw, vh, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                        iptv_tex_w_ = vw; iptv_tex_h_ = vh;
                    }
                    else
                    {
                        glBindTexture(GL_TEXTURE_2D, video_tex_);
                        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vw, vh, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                    }
                }''')
# aggiungi il membro di stato
s = rep(s, '''    bool dlcap_on_ = false;           // v7.23: cattura sulla console attiva''',
        '''    mutable int iptv_tex_w_ = 0, iptv_tex_h_ = 0; // v8.00: dimensioni cache per glTexSubImage
    bool dlcap_on_ = false;           // v7.23: cattura sulla console attiva''')
save('src/concepts/psplay.cpp', s)
print('patch_v800_b_iptv_tex: ok')
