// PS Play Native GL v7.31 - effetti video su GPU (solo OpenGL, nessuna dipendenza dall'app)
//
//  - upscale(): AMD FidelityFX Super Resolution 1 (FSR 1.0, licenza MIT): EASU (ingrandimento
//    adattivo ai bordi, 12 campioni + antiringing) + RCAS (nitidezza adattiva al contrasto)
//  - motion() + interpolate(): frame generation con compensazione del movimento: vettori a
//    blocchi di 16 px (ricerca grossolana +-32 px, poi fine), fotogramma intermedio ottenuto
//    spostando i pixel lungo il movimento; dove la stima non e' affidabile o c'e' occlusione,
//    fotogramma piu' vicino (niente immagini doppie)
//  - grade(): HDR10 (PQ) e HLG -> SDR (gamut BT.2020 -> BT.709, tone mapping ACES), look
//    "HDR", Cinema, Vivido, Pellicola, Notte, piu' luminosita'/contrasto/saturazione
//
// Ogni passaggio salva e ripristina lo stato OpenGL che tocca.
#pragma once

#include <GL/glcorearb.h>

#include <algorithm>
#include <string>

namespace psplay
{
namespace vfx
{

enum Look
{
    kLookNormal = 0,
    kLookHdr,
    kLookCinema,
    kLookVivid,
    kLookFilm,
    kLookNight,
    kLookCount
};

struct Grade
{
    int source = 0;    // 0 SDR, 1 HDR10 (PQ), 2 HLG
    int look = kLookNormal;
    float bright = 0.0f, contrast = 1.0f, sat = 1.0f;
    float time = 0.0f; // per la grana
};

class VideoFx
{
  public:
    // ultimo errore di compilazione (vuoto se tutto ok)
    const std::string &error() const { return err_; }

    // vettori di movimento tra prev e cur (chiamare quando arriva un fotogramma nuovo)
    // v9.86: hierarchical motion. Luma pyramids of both frames (1/2, 1/4, 1/8); a full search of +-8 px at 1/8
    // (+-64 px in the frame), refined by +-2 px at 1/4 and 1/2 starting from the best of the coarser level's 3x3
    // neighbours; dense 4x4 SAD per block; a 3x3 vector median on the result. Blocks of 8 frame pixels.
    void motion(GLuint prev, GLuint cur, int w, int h)
    {
        if (!ready())
            return;
        if (!p_pyr_ || !p_hbm_ || !p_vmed_ || w < 64 || h < 64) // the v7.31 single pass (16 px blocks)
        {
            Saved s0;
            mot_.ensure((w + 15) / 16, (h + 15) / 16, GL_RGBA16F, false);
            draw(p_mot_, mot_, [&] {
                bind(0, prev);
                bind(1, cur);
                uni_i(p_mot_, "tp", 0);
                uni_i(p_mot_, "tc", 1);
                uni_2f(p_mot_, "px", 1.0f / w, 1.0f / h);
                uni_2f(p_mot_, "bs", 16.0f / w, 16.0f / h);
            });
            mot_w_ = w;
            mot_h_ = h;
            hier_ = false;
            return;
        }
        hier_ = true;
        Saved s;
        int lw[4] = {w, 0, 0, 0}, lh[4] = {h, 0, 0, 0};
        for (int l = 1; l < 4; ++l) { lw[l] = std::max(8, (lw[l - 1] + 1) / 2); lh[l] = std::max(8, (lh[l - 1] + 1) / 2); }
        for (int f = 0; f < 2; ++f) // the pyramids
            for (int l = 1; l < 4; ++l)
            {
                Target &dst = pyr_[f][l];
                dst.ensure(lw[l], lh[l], GL_RGBA8, false);
                const GLuint src = l == 1 ? (f == 0 ? prev : cur) : pyr_[f][l - 1].tex;
                draw(p_pyr_, dst, [&] {
                    bind(0, src);
                    uni_i(p_pyr_, "t", 0);
                    uni_i(p_pyr_, "rgb", l == 1 ? 1 : 0);
                });
            }
        for (int l = 3; l >= 1; --l) // coarse to fine
        {
            Target &fld = fld_[l];
            fld.ensure((lw[l] + 3) / 4, (lh[l] + 3) / 4, GL_RGBA16F, false);
            const bool coarsest = l == 3;
            draw(p_hbm_, fld, [&] {
                bind(0, pyr_[0][l].tex);
                bind(1, pyr_[1][l].tex);
                bind(2, coarsest ? pyr_[0][l].tex : fld_[l + 1].tex);
                uni_i(p_hbm_, "tp", 0);
                uni_i(p_hbm_, "tc", 1);
                uni_i(p_hbm_, "tf", 2);
                uni_i(p_hbm_, "coarsest", coarsest ? 1 : 0);
                uni_i(p_hbm_, "range", coarsest ? 8 : 2);
            });
        }
        // the 3x3 vector median, in frame pixels (level 1 is half size: x2)
        mot_.ensure(fld_[1].w, fld_[1].h, GL_RGBA16F, false);
        draw(p_vmed_, mot_, [&] {
            bind(0, fld_[1].tex);
            uni_i(p_vmed_, "tm", 0);
            uni_f(p_vmed_, "scale", 2.0f);
        });
        mot_w_ = w;
        mot_h_ = h;
    }

    // fotogramma intermedio a t (0 = prev, 1 = cur)
    GLuint interpolate(GLuint prev, GLuint cur, int w, int h, float t)
    {
        if (!ready() || mot_w_ != w || mot_h_ != h)
            return t < 0.5f ? prev : cur;
        Saved s;
        itp_.ensure(w, h, GL_RGBA8, true);
        draw(p_itp_, itp_, [&] {
            bind(0, prev);
            bind(1, cur);
            bind(2, mot_.tex);
            uni_i(p_itp_, "tp", 0);
            uni_i(p_itp_, "tc", 1);
            uni_i(p_itp_, "tm", 2);
            uni_f(p_itp_, "t", t);
            uni_2f(p_itp_, "px", 1.0f / w, 1.0f / h);
        });
        return itp_.tex;
    }

    GLuint grade(GLuint src, int w, int h, const Grade &g)
    {
        if (!ready())
            return src;
        Saved s;
        grd_.ensure(w, h, GL_RGBA8, true);
        draw(p_grd_, grd_, [&] {
            bind(0, src);
            uni_i(p_grd_, "t", 0);
            uni_i(p_grd_, "src", g.source);
            uni_i(p_grd_, "look", g.look);
            uni_f(p_grd_, "ubr", g.bright);
            uni_f(p_grd_, "uct", g.contrast);
            uni_f(p_grd_, "ust", g.sat);
            uni_f(p_grd_, "time", g.time);
        });
        return grd_.tex;
    }

    // FSR 1: da sw x sh a dw x dh; sharp_stops 0 = massima nitidezza, 2 = leggera
    GLuint upscale(GLuint src, int sw, int sh, int dw, int dh, float sharp_stops = 0.25f)
    {
        if (!ready())
            return src;
        Saved s;
        easu_.ensure(dw, dh, GL_RGBA8, true);
        draw(p_easu_, easu_, [&] {
            bind(0, src);
            uni_i(p_easu_, "t", 0);
            uni_2f(p_easu_, "insz", static_cast<float>(sw), static_cast<float>(sh));
            uni_2f(p_easu_, "outsz", static_cast<float>(dw), static_cast<float>(dh));
        });
        rcas_.ensure(dw, dh, GL_RGBA8, true);
        draw(p_rcas_, rcas_, [&] {
            bind(0, easu_.tex);
            uni_i(p_rcas_, "t", 0);
            uni_f(p_rcas_, "sharp", exp2f_(sharp_stops)); // 2^-stop (0 = massima)
        });
        return rcas_.tex;
    }

    bool ready()
    {
        if (state_ == 0)
            state_ = build() ? 1 : -1;
        return state_ == 1;
    }

  private:
    struct Target
    {
        GLuint tex = 0, fbo = 0;
        int w = 0, h = 0;
        GLenum fmt = 0;
        void ensure(int nw, int nh, GLenum f, bool linear)
        {
            if (tex && w == nw && h == nh && fmt == f)
                return;
            if (fbo)
                glDeleteFramebuffers(1, &fbo);
            if (tex)
                glDeleteTextures(1, &tex);
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(f), nw, nh, 0, GL_RGBA,
                         f == GL_RGBA16F ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, nullptr);
            const GLint flt = linear || f == GL_RGBA16F ? GL_LINEAR : GL_NEAREST;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, flt);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, flt);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glGenFramebuffers(1, &fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
            w = nw;
            h = nh;
            fmt = f;
        }
    };

    // stato OpenGL toccato dai passaggi
    struct Saved
    {
        GLint fbo = 0, prog = 0, vao = 0, active = 0, tex[3] = {0, 0, 0}, vp[4] = {0, 0, 0, 0};
        GLboolean blend = GL_FALSE, scissor = GL_FALSE, depth = GL_FALSE;
        Saved()
        {
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
            glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
            glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
            glGetIntegerv(GL_VIEWPORT, vp);
            for (int i = 0; i < 3; ++i)
            {
                glActiveTexture(GL_TEXTURE0 + i);
                glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex[i]);
            }
            blend = glIsEnabled(GL_BLEND);
            scissor = glIsEnabled(GL_SCISSOR_TEST);
            depth = glIsEnabled(GL_DEPTH_TEST);
        }
        ~Saved()
        {
            for (int i = 0; i < 3; ++i)
            {
                glActiveTexture(GL_TEXTURE0 + i);
                glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tex[i]));
            }
            glActiveTexture(static_cast<GLenum>(active));
            glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
            glUseProgram(static_cast<GLuint>(prog));
            glBindVertexArray(static_cast<GLuint>(vao));
            glViewport(vp[0], vp[1], vp[2], vp[3]);
            blend ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
            scissor ? glEnable(GL_SCISSOR_TEST) : glDisable(GL_SCISSOR_TEST);
            depth ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
        }
    };

    template <class F>
    void draw(GLuint prog, Target &t, F setup)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        glViewport(0, 0, t.w, t.h);
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glUseProgram(prog);
        glBindVertexArray(vao_);
        setup();
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    static void bind(int unit, GLuint tex)
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, tex);
    }
    static void uni_i(GLuint p, const char *n, int v) { glUniform1i(glGetUniformLocation(p, n), v); }
    static void uni_f(GLuint p, const char *n, float v) { glUniform1f(glGetUniformLocation(p, n), v); }
    static void uni_2f(GLuint p, const char *n, float a, float b) { glUniform2f(glGetUniformLocation(p, n), a, b); }
    static float exp2f_(float x)
    {
        // 2^-x per x in [0, 4] senza <cmath>
        float r = 1.0f;
        while (x >= 1.0f)
        {
            r *= 0.5f;
            x -= 1.0f;
        }
        return r * (1.0f - 0.6931472f * x + 0.2402265f * x * x - 0.0555041f * x * x * x);
    }

    GLuint compile(const char *fs_src, const char *name)
    {
        static const char *kVS = "#version 300 es\n"
                                 "out vec2 uv;\n"
                                 "void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
                                 "uv=p;gl_Position=vec4(p*2.0-1.0,0.0,1.0);}";
        auto one = [&](GLenum type, const char *src) -> GLuint {
            GLuint sh = glCreateShader(type);
            glShaderSource(sh, 1, &src, nullptr);
            glCompileShader(sh);
            GLint ok = 0;
            glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
            if (!ok)
            {
                char log[1024] = {0};
                glGetShaderInfoLog(sh, sizeof(log) - 1, nullptr, log);
                err_ += std::string(name) + ": " + log + "\n";
                glDeleteShader(sh);
                return 0;
            }
            return sh;
        };
        const GLuint vs = one(GL_VERTEX_SHADER, kVS), fs = one(GL_FRAGMENT_SHADER, fs_src);
        GLuint p = 0;
        if (vs && fs)
        {
            p = glCreateProgram();
            glAttachShader(p, vs);
            glAttachShader(p, fs);
            glLinkProgram(p);
            GLint ok = 0;
            glGetProgramiv(p, GL_LINK_STATUS, &ok);
            if (!ok)
            {
                err_ += std::string(name) + ": link failed\n";
                glDeleteProgram(p);
                p = 0;
            }
        }
        if (vs)
            glDeleteShader(vs);
        if (fs)
            glDeleteShader(fs);
        return p;
    }

    bool build()
    {
        Saved s;
        glGenVertexArrays(1, &vao_);
        p_mot_ = compile(kMotion, "motion");
        p_pyr_ = compile(kPyr, "pyramid");     // v9.86
        p_hbm_ = compile(kHbm, "block match"); // v9.86
        p_vmed_ = compile(kVmed, "median");    // v9.86
        p_itp_ = compile(kInterp, "interp");
        p_grd_ = compile(kGrade, "grade");
        p_easu_ = compile(kEasu, "easu");
        p_rcas_ = compile(kRcas, "rcas");
        // v9.86: the hierarchical motion is optional - if one of its shaders does not compile on a console, motion()
        // falls back to the single-pass block match instead of switching every effect off
        return p_mot_ && p_itp_ && p_grd_ && p_easu_ && p_rcas_;
    }

    // ------------------------------------------------------------------ shader
    static constexpr const char *kMotion = R"GLSL(#version 300 es
precision highp float;
in vec2 uv; out vec4 o;
uniform sampler2D tp, tc; uniform vec2 px, bs;
float lum(vec2 p, bool cur){ vec3 c = cur ? texture(tc, p).rgb : texture(tp, p).rgb; return dot(c, vec3(0.299, 0.587, 0.114)); }
float sad(vec2 c, vec2 d){
  float s = 0.0;
  for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
    vec2 q = c + (vec2(float(x), float(y)) - 1.5) * bs * 0.25;
    s += abs(lum(q, false) - lum(q + d, true));
  }
  return s * (1.0 / 16.0);
}
void main(){
  vec2 c = (floor(gl_FragCoord.xy) + 0.5) * bs;   // centro del blocco
  vec2 best = vec2(0.0);
  float bsad = sad(c, best) - 0.004;               // preferenza per "fermo"
  for (int y = -4; y <= 4; ++y) for (int x = -4; x <= 4; ++x) {
    vec2 d = vec2(float(x), float(y)) * 8.0 * px;
    float s = sad(c, d);
    if (s < bsad) { bsad = s; best = d; }
  }
  vec2 b0 = best;
  for (int y = -3; y <= 3; ++y) for (int x = -3; x <= 3; ++x) {
    vec2 d = b0 + vec2(float(x), float(y)) * 2.0 * px;
    float s = sad(c, d);
    if (s < bsad) { bsad = s; best = d; }
  }
  vec2 b1 = best;
  for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
    vec2 d = b1 + vec2(float(x), float(y)) * px;
    float s = sad(c, d);
    if (s < bsad) { bsad = s; best = d; }
  }
  o = vec4(best / px, bsad, 1.0);                  // pixel e errore medio
}
)GLSL";

    // v9.86: half size, luma in r (from the RGB frame at the first level)
    static constexpr const char *kPyr = R"GLSL(#version 300 es
precision highp float;
in vec2 uv; out vec4 o;
uniform sampler2D t; uniform int rgb;
float l(ivec2 p){ ivec2 sz = textureSize(t, 0); vec4 c = texelFetch(t, clamp(p, ivec2(0), sz - 1), 0);
  return rgb == 1 ? dot(c.rgb, vec3(0.299, 0.587, 0.114)) : c.r; }
void main(){
  ivec2 q = ivec2(gl_FragCoord.xy) * 2;
  float v = 0.25 * (l(q) + l(q + ivec2(1, 0)) + l(q + ivec2(0, 1)) + l(q + ivec2(1, 1)));
  o = vec4(v, v, v, 1.0);
}
)GLSL";

    // v9.86: one level of the hierarchical block match (blocks of 4 level pixels, dense SAD)
    static constexpr const char *kHbm = R"GLSL(#version 300 es
precision highp float;
in vec2 uv; out vec4 o;
uniform sampler2D tp, tc, tf; uniform int coarsest, range;
ivec2 SZ;
float lp(ivec2 p){ return texelFetch(tp, clamp(p, ivec2(0), SZ - 1), 0).r; }
float lc(vec2 p){ return texture(tc, (p + 0.5) / vec2(SZ)).r; }
float sad(ivec2 b, vec2 d){
  float s = 0.0;
  for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
    ivec2 q = b + ivec2(x, y);
    s += abs(lp(q) - lc(vec2(q) + d));
  }
  return s * (1.0 / 16.0);
}
void main(){
  SZ = textureSize(tp, 0);
  ivec2 bi = ivec2(gl_FragCoord.xy), b = bi * 4;
  vec2 best = vec2(0.0);
  float bs = sad(b, best) - 0.003;                 // a preference for "still" (logos, subtitles)
  if (coarsest == 0) {                             // the coarser level's guesses, x2, around this block
    ivec2 fs = textureSize(tf, 0), cb = bi / 2;
    for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
      vec2 d = texelFetch(tf, clamp(cb + ivec2(i, j), ivec2(0), fs - 1), 0).xy * 2.0;
      float s = sad(b, d);
      if (s < bs) { bs = s; best = d; }
    }
  }
  vec2 c0 = best;
  for (int y = -8; y <= 8; ++y) for (int x = -8; x <= 8; ++x) {
    if (abs(x) > range || abs(y) > range) continue;
    vec2 d = c0 + vec2(float(x), float(y));
    float s = sad(b, d);
    if (s < bs) { bs = s; best = d; }
  }
  o = vec4(best, bs, 1.0);
}
)GLSL";

    // v9.86: 3x3 vector median (the vector closest to its neighbours), scaled to frame pixels
    static constexpr const char *kVmed = R"GLSL(#version 300 es
precision highp float;
in vec2 uv; out vec4 o;
uniform sampler2D tm; uniform float scale;
void main(){
  ivec2 sz = textureSize(tm, 0), p = ivec2(gl_FragCoord.xy);
  vec4 v[9];
  for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) v[j * 3 + i] = texelFetch(tm, clamp(p + ivec2(i - 1, j - 1), ivec2(0), sz - 1), 0);
  int bi = 4; float bd = 1e9;
  for (int a = 0; a < 9; ++a) {
    float d = 0.0;
    for (int b = 0; b < 9; ++b) d += length(v[a].xy - v[b].xy);
    if (d < bd) { bd = d; bi = a; }
  }
  o = vec4(v[bi].xy * scale, v[bi].z, 1.0);
}
)GLSL";

    static constexpr const char *kInterp = R"GLSL(#version 300 es
precision highp float;
in vec2 uv; out vec4 o;
uniform sampler2D tp, tc, tm; uniform float t; uniform vec2 px;
// errore locale di un vettore candidato: le due proiezioni devono coincidere in un intorno
float err(vec2 d, out vec3 mixed){
  vec2 pa = uv - d * t, pb = uv + d * (1.0 - t);
  vec3 a = texture(tp, pa).rgb, b = texture(tc, pb).rgb;
  mixed = mix(a, b, t);
  vec2 ox = vec2(px.x * 2.0, 0.0), oy = vec2(0.0, px.y * 2.0);
  return length(a - b)
       + 0.5 * (length(texture(tp, pa + ox).rgb - texture(tc, pb + ox).rgb)
              + length(texture(tp, pa - ox).rgb - texture(tc, pb - ox).rgb)
              + length(texture(tp, pa + oy).rgb - texture(tc, pb + oy).rgb)
              + length(texture(tp, pa - oy).rgb - texture(tc, pb - oy).rgb));
}
void main(){
  ivec2 msz = textureSize(tm, 0);
  vec2 bp = uv * vec2(msz) - 0.5;
  ivec2 b0 = ivec2(floor(bp + 0.5));
  vec3 best_c; float best = err(vec2(0.0), best_c);       // candidato "fermo" (loghi, sottotitoli)
  float best_mag = 0.0;                                   // v1.005: how far the winning vector moves
  for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) { // v9.86: the 9 neighbouring blocks' vectors
    vec2 d = texelFetch(tm, clamp(b0 + ivec2(i, j), ivec2(0), msz - 1), 0).xy * px;
    // v1.005 (log #73: frame-gen warps): discard an implausibly large vector (scene cut / fast pan) - it is the
    // main source of the tearing/ghosting artefacts; such a block simply shows the real frame.
    if (max(abs(d.x), abs(d.y)) > 0.10) continue;
    vec3 c; float e = err(d, c);
    if (e < best) { best = e; best_c = c; best_mag = length(d); }
  }
  vec3 near = t < 0.5 ? texture(tp, uv).rgb : texture(tc, uv).rgb;
  // v1.005: fall back to the real frame sooner (0.14..0.42, was 0.25..0.6) and also when the motion is large and the
  // match is only so-so - that combination is exactly what produced visible warping.
  float fb = smoothstep(0.14, 0.42, best);
  fb = max(fb, smoothstep(0.03, 0.08, best_mag) * smoothstep(0.10, 0.30, best));
  o = vec4(mix(best_c, near, clamp(fb, 0.0, 1.0)), 1.0);
}
)GLSL";

    static constexpr const char *kGrade = R"GLSL(#version 300 es
precision highp float;
in vec2 uv; out vec4 o;
uniform sampler2D t; uniform int src, look; uniform float ubr, uct, ust, time;
vec3 pq_to_nits(vec3 e){
  const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
  vec3 p = pow(clamp(e, 0.0, 1.0), vec3(1.0 / m2));
  return pow(max(p - c1, 0.0) / (c2 - c3 * p), vec3(1.0 / m1)) * 10000.0;
}
vec3 hlg_to_nits(vec3 e){
  const float a = 0.17883277, b = 0.28466892, c = 0.55991073;
  vec3 lo = e * e / 3.0, hi = (exp((e - c) / a) + b) / 12.0;
  vec3 s = mix(lo, hi, step(vec3(0.5), e));                // luce di scena 0..1
  float ys = dot(s, vec3(0.2627, 0.6780, 0.0593));
  return 1000.0 * pow(max(ys, 1e-6), 0.2) * s;             // OOTF per 1000 nit
}
vec3 aces(vec3 x){ return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
float luma(vec3 c){ return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
float hash(vec2 p){ return fract(sin(dot(p, vec2(12.9898, 78.233)) + time * 17.0) * 43758.5453); }
void main(){
  vec3 c = texture(t, uv).rgb;
  if (src > 0) {                                           // HDR10 / HLG -> SDR
    vec3 L = src == 1 ? pq_to_nits(c) : hlg_to_nits(c);
    const mat3 M = mat3(1.6605, -0.1246, -0.0182, -0.5876, 1.1329, -0.1006, -0.0728, -0.0083, 1.1187);
    L = max(M * L, 0.0);
    c = pow(aces(L / 100.0), vec3(1.0 / 2.2));  // v7.93: 100 nit di riferimento
  }
  float l = luma(c);
  if (look == 1) {                                         // HDR: curva a S + vibranza + luci
    c = mix(c, smoothstep(0.0, 1.0, c), 0.35);
    float sat = max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b);
    c = mix(vec3(luma(c)), c, 1.0 + 0.45 * (1.0 - sat));
    c += max(c - 0.75, 0.0) * 0.25;
  } else if (look == 2) {                                  // Cinema: contrasto filmico, ombre fredde, luci calde
    c = mix(c, smoothstep(0.02, 0.98, c), 0.5);
    c += vec3(-0.02, 0.0, 0.035) * (1.0 - l) + vec3(0.035, 0.01, -0.03) * l;
    c *= 1.0 - 0.28 * smoothstep(0.35, 0.9, length(uv - 0.5) * 1.35);
  } else if (look == 3) {                                  // Vivido
    float sat = max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b);
    c = mix(vec3(l), c, 1.0 + 0.6 * (1.0 - sat));
    c = (c - 0.5) * 1.08 + 0.5;
  } else if (look == 4) {                                  // Pellicola: curva, caldo, grana, vignetta
    c = mix(c, smoothstep(0.0, 1.0, c), 0.4);
    c *= vec3(1.04, 1.0, 0.92);
    c += (hash(uv * 1000.0) - 0.5) * 0.045;
    c *= 1.0 - 0.32 * smoothstep(0.3, 0.9, length(uv - 0.5) * 1.35);
  } else if (look == 5) {                                  // Notte: meno blu, piu' morbido
    c *= vec3(1.0, 0.93, 0.72);
    c = mix(c, vec3(luma(c)), 0.1) * 0.94;
  }
  l = luma(c);
  c = mix(vec3(l), c, ust);
  c = (c - 0.5) * uct + 0.5 + ubr;
  o = vec4(clamp(c, 0.0, 1.0), 1.0);
}
)GLSL";

    // FSR 1.0 EASU (AMD FidelityFX, MIT) - porting GLSL
    static constexpr const char *kEasu = R"GLSL(#version 300 es
precision highp float;
in vec2 uv; out vec4 o;
uniform sampler2D t; uniform vec2 insz, outsz;
vec3 F(ivec2 p){ return texelFetch(t, clamp(p, ivec2(0), ivec2(insz) - 1), 0).rgb; }
float L(vec3 c){ return c.g + 0.5 * (c.r + c.b); }
void setF(inout vec2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE){
  float dc = lD - lC, cb = lC - lB;
  float lenX = max(abs(dc), abs(cb)); lenX = lenX > 0.0 ? 1.0 / lenX : 0.0;
  float dirX = lD - lB; dir.x += dirX * w;
  lenX = clamp(abs(dirX) * lenX, 0.0, 1.0); lenX *= lenX; len += lenX * w;
  float ec = lE - lC, ca = lC - lA;
  float lenY = max(abs(ec), abs(ca)); lenY = lenY > 0.0 ? 1.0 / lenY : 0.0;
  float dirY = lE - lA; dir.y += dirY * w;
  lenY = clamp(abs(dirY) * lenY, 0.0, 1.0); lenY *= lenY; len += lenY * w;
}
void tap(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len2, float lob, float clp, vec3 c){
  vec2 v = vec2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len2;
  float d2 = min(dot(v, v), clp);
  float wB = 0.4 * d2 - 1.0, wA = lob * d2 - 1.0;
  wB *= wB; wA *= wA;
  wB = 1.5625 * wB - 0.5625;
  float w = wB * wA;
  aC += c * w; aW += w;
}
void main(){
  vec2 pp = (floor(gl_FragCoord.xy) + 0.5) * (insz / outsz) - 0.5;
  vec2 fp = floor(pp); pp -= fp;
  ivec2 i = ivec2(fp);
  vec3 b = F(i + ivec2(0, -1)), c = F(i + ivec2(1, -1));
  vec3 e = F(i + ivec2(-1, 0)), f = F(i), g = F(i + ivec2(1, 0)), h = F(i + ivec2(2, 0));
  vec3 ii = F(i + ivec2(-1, 1)), j = F(i + ivec2(0, 1)), k = F(i + ivec2(1, 1)), l = F(i + ivec2(2, 1));
  vec3 n = F(i + ivec2(0, 2)), oo = F(i + ivec2(1, 2));
  float bL = L(b), cL = L(c), eL = L(e), fL = L(f), gL = L(g), hL = L(h), iL = L(ii), jL = L(j), kL = L(k), lL = L(l), nL = L(n), oL = L(oo);
  vec2 dir = vec2(0.0); float len = 0.0;
  setF(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
  setF(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
  setF(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
  setF(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
  float dir2 = dot(dir, dir);
  bool zro = dir2 < 1.0 / 32768.0;
  dir = zro ? vec2(1.0, 0.0) : dir * inversesqrt(dir2);
  len = len * 0.5; len *= len;
  float stretch = 1.0 / max(abs(dir.x), abs(dir.y));
  vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
  float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
  float clp = 1.0 / lob;
  vec3 aC = vec3(0.0); float aW = 0.0;
  tap(aC, aW, vec2( 0.0, -1.0) - pp, dir, len2, lob, clp, b);
  tap(aC, aW, vec2( 1.0, -1.0) - pp, dir, len2, lob, clp, c);
  tap(aC, aW, vec2(-1.0,  1.0) - pp, dir, len2, lob, clp, ii);
  tap(aC, aW, vec2( 0.0,  1.0) - pp, dir, len2, lob, clp, j);
  tap(aC, aW, vec2( 0.0,  0.0) - pp, dir, len2, lob, clp, f);
  tap(aC, aW, vec2(-1.0,  0.0) - pp, dir, len2, lob, clp, e);
  tap(aC, aW, vec2( 1.0,  1.0) - pp, dir, len2, lob, clp, k);
  tap(aC, aW, vec2( 2.0,  1.0) - pp, dir, len2, lob, clp, l);
  tap(aC, aW, vec2( 2.0,  0.0) - pp, dir, len2, lob, clp, h);
  tap(aC, aW, vec2( 1.0,  0.0) - pp, dir, len2, lob, clp, g);
  tap(aC, aW, vec2( 1.0,  2.0) - pp, dir, len2, lob, clp, oo);
  tap(aC, aW, vec2( 0.0,  2.0) - pp, dir, len2, lob, clp, n);
  vec3 mn = min(min(f, g), min(j, k)), mx = max(max(f, g), max(j, k));
  o = vec4(clamp(aC / aW, mn, mx), 1.0);   // antiringing
}
)GLSL";

    // FSR 1.0 RCAS (AMD FidelityFX, MIT) - porting GLSL
    static constexpr const char *kRcas = R"GLSL(#version 300 es
precision highp float;
in vec2 uv; out vec4 o;
uniform sampler2D t; uniform float sharp;
void main(){
  ivec2 p = ivec2(gl_FragCoord.xy), m = textureSize(t, 0) - 1;
  vec3 b = texelFetch(t, clamp(p + ivec2(0, -1), ivec2(0), m), 0).rgb;
  vec3 d = texelFetch(t, clamp(p + ivec2(-1, 0), ivec2(0), m), 0).rgb;
  vec3 e = texelFetch(t, p, 0).rgb;
  vec3 f = texelFetch(t, clamp(p + ivec2(1, 0), ivec2(0), m), 0).rgb;
  vec3 h = texelFetch(t, clamp(p + ivec2(0, 1), ivec2(0), m), 0).rgb;
  vec3 mn4 = min(min(b, d), min(f, h)), mx4 = max(max(b, d), max(f, h));
  vec3 hitMin = mn4 / (4.0 * mx4 + 1e-5);
  vec3 hitMax = (1.0 - mx4) / (4.0 * mn4 - 4.0 - 1e-5);
  vec3 lobeRGB = max(-hitMin, hitMax);
  float lobe = max(-0.1875, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * sharp;
  o = vec4(clamp((lobe * (b + d + h + f) + e) / (4.0 * lobe + 1.0), 0.0, 1.0), 1.0);
}
)GLSL";

    std::string err_;
    int state_ = 0;
    GLuint vao_ = 0, p_mot_ = 0, p_itp_ = 0, p_grd_ = 0, p_easu_ = 0, p_rcas_ = 0, p_pyr_ = 0, p_hbm_ = 0, p_vmed_ = 0;
    Target mot_, itp_, grd_, easu_, rcas_;
    Target pyr_[2][4], fld_[4]; // v9.86: luma pyramids of the two frames, motion fields per level
    int mot_w_ = 0, mot_h_ = 0;
    bool hier_ = false;
  public:
    bool hierarchical() const { return hier_; } // v9.86: which motion estimate ran (for the player's Options)
  private:
};

} // namespace vfx
} // namespace psplay
