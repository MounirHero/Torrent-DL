// PS Play Native GL v7.36 - custodie 3D (coverflow) per gli emulatori.
// Renderer OpenGL autonomo: scatole in prospettiva con copertina, dorso, spessore, luce e
// riflesso sul pavimento, disegnate in una texture (MSAA 4x) che la pagina mostra.
// Nessuna dipendenza dall'app; salva e ripristina lo stato OpenGL che tocca.
#pragma once

#include <GL/glcorearb.h>

#include <cmath>
#include <string>
#include <vector>

namespace psplay
{
namespace case3d
{

enum Style
{
    kJewel = 0, // CD PS1: quadrata, sottile, plastica lucida, cerniera nera
    kCartBox,   // scatola di cartone verticale (NES, Atari 7800)
    kClam,      // custodia in plastica nera (Mega Drive, Master System)
    kSmallBox,  // scatola piccola quasi quadrata (Game Boy)
    kHandheld,  // custodia portatile (Game Gear)
    kPs5,       // v1.004: PS5 game case - translucent blue plastic, white insert with the header band, cover below it
    kTile,      // v1.004: a square tile (a PS Play function): the icon on the front, edges in the tile's colour
};

struct Item
{
    GLuint cover = 0; // 0 = copertina generata col colore del sistema
    int style = kCartBox;
    float spine[3] = {0.8f, 0.1f, 0.1f};
    GLuint band = 0;  // v1.004: kTile - the logo texture shown in the (black) header band; v1.005: kPs5 - the PS5 logo on the white band
    GLuint spine_tex = 0; // v1.005: the spine print (white ink in alpha): PS5 logo on top + the title, rotated, below
};

class Shelf
{
  public:
    const std::string &error() const { return err_; }

    // disegna lo scaffale con la custodia "focus" (frazionaria: animazione) al centro
    GLuint render(const std::vector<Item> &items, float focus, int w, int h, float time, float focus_grow = 1.0f)
    {
        focus_grow_ = focus_grow;
        return render_impl(items, focus, w, h, time);
    }
    float focus_grow_ = 1.0f;
    GLuint render_impl(const std::vector<Item> &items, float focus, int w, int h, float time)
    {
        if (!ready())
            return 0;
        Saved saved;
        ensure_targets(w, h);
        if (!ms_fbo_)
        {
            err_ = "3D framebuffer not available";
            return 0;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, ms_fbo_);
        glViewport(0, 0, w, h);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(prog_);
        glBindVertexArray(vao_);

        // camera
        float proj[16], view[16], vp[16];
        perspective(proj, 26.0f * 3.14159265f / 180.0f, static_cast<float>(w) / static_cast<float>(h), 0.5f, 60.0f);
        const float eye[3] = {0.0f, 0.55f, 10.5f};
        look_at(view, eye, 0.0f, -0.05f, 0.0f);
        mul(vp, proj, view);
        glUniformMatrix4fv(glGetUniformLocation(prog_, "vp"), 1, GL_FALSE, vp);
        glUniform3f(glGetUniformLocation(prog_, "eye"), eye[0], eye[1], eye[2]);
        glUniform3f(glGetUniformLocation(prog_, "light"), -0.35f, 0.55f, 0.75f);
        glUniform1f(glGetUniformLocation(prog_, "floorY"), -1.0f);
        glUniform1f(glGetUniformLocation(prog_, "time"), time);
        glUniform1i(glGetUniformLocation(prog_, "cover"), 0);
        glUniform1i(glGetUniformLocation(prog_, "band"), 1); // v1.004: the logo band texture on unit 1
        glUniform1i(glGetUniformLocation(prog_, "spinet"), 2); // v1.005: the spine print on unit 2
        glActiveTexture(GL_TEXTURE0);

        const int n = static_cast<int>(items.size());
        const int lo = std::max(0, static_cast<int>(std::floor(focus)) - 7);
        const int hi = std::min(n - 1, static_cast<int>(std::ceil(focus)) + 7);
        // 1) riflessi (trasparenti, senza scrivere la profondita')
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        for (int pass = 0; pass < 2; ++pass)
        {
            if (pass == 1)
            {
                glDepthMask(GL_TRUE);
                glDisable(GL_BLEND);
            }
            // dall'esterno verso il centro: le laterali dietro, la centrale per ultima
            for (int k = 0; k <= 7; ++k)
                for (int sgn : {-1, 1})
                {
                    if (k == 7 && sgn == 1)
                        continue; // la centrale una volta sola
                    const int i = static_cast<int>(std::lround(focus)) + sgn * (7 - k);
                    if (i < lo || i > hi)
                        continue;
                    draw_case(items[static_cast<std::size_t>(i)], static_cast<float>(i) - focus, pass == 0);
                }
        }
        glDepthMask(GL_TRUE);

        // risolve l'MSAA nella texture
        glBindFramebuffer(GL_READ_FRAMEBUFFER, ms_fbo_);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, out_fbo_);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        return out_tex_;
    }

    bool ready()
    {
        if (state_ == 0)
            state_ = build() ? 1 : -1;
        return state_ == 1;
    }

  private:
    struct Saved
    {
        GLint fbo = 0, rfbo = 0, prog = 0, vao = 0, active = 0, tex0 = 0, vp[4] = {0, 0, 0, 0}, sfa = 0, dfa = 0, src = 0, dst = 0;
        GLboolean blend = GL_FALSE, depth = GL_FALSE, scissor = GL_FALSE, cull = GL_FALSE, dmask = GL_TRUE;
        GLfloat clear[4] = {0, 0, 0, 0};
        Saved()
        {
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfbo);
            glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
            glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
            glActiveTexture(GL_TEXTURE0);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
            glGetIntegerv(GL_VIEWPORT, vp);
            glGetIntegerv(GL_BLEND_SRC_RGB, &src);
            glGetIntegerv(GL_BLEND_DST_RGB, &dst);
            glGetIntegerv(GL_BLEND_SRC_ALPHA, &sfa);
            glGetIntegerv(GL_BLEND_DST_ALPHA, &dfa);
            glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
            glGetBooleanv(GL_DEPTH_WRITEMASK, &dmask);
            blend = glIsEnabled(GL_BLEND);
            depth = glIsEnabled(GL_DEPTH_TEST);
            scissor = glIsEnabled(GL_SCISSOR_TEST);
            cull = glIsEnabled(GL_CULL_FACE);
        }
        ~Saved()
        {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tex0));
            glActiveTexture(static_cast<GLenum>(active));
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(fbo));
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(rfbo));
            glUseProgram(static_cast<GLuint>(prog));
            glBindVertexArray(static_cast<GLuint>(vao));
            glViewport(vp[0], vp[1], vp[2], vp[3]);
            glBlendFuncSeparate(static_cast<GLenum>(src), static_cast<GLenum>(dst), static_cast<GLenum>(sfa),
                                static_cast<GLenum>(dfa));
            glClearColor(clear[0], clear[1], clear[2], clear[3]);
            glDepthMask(dmask);
            blend ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
            depth ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
            scissor ? glEnable(GL_SCISSOR_TEST) : glDisable(GL_SCISSOR_TEST);
            cull ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
        }
    };

    // ------------------------------------------------------------------ matrici (colonna principale)
    static void ident(float *m)
    {
        for (int i = 0; i < 16; ++i)
            m[i] = (i % 5 == 0) ? 1.0f : 0.0f;
    }
    static void mul(float *r, const float *a, const float *b)
    {
        float t[16];
        for (int c = 0; c < 4; ++c)
            for (int rr = 0; rr < 4; ++rr)
            {
                float s = 0.0f;
                for (int k = 0; k < 4; ++k)
                    s += a[k * 4 + rr] * b[c * 4 + k];
                t[c * 4 + rr] = s;
            }
        for (int i = 0; i < 16; ++i)
            r[i] = t[i];
    }
    static void perspective(float *m, float fovy, float aspect, float zn, float zf)
    {
        const float f = 1.0f / std::tan(fovy * 0.5f);
        for (int i = 0; i < 16; ++i)
            m[i] = 0.0f;
        m[0] = f / aspect;
        m[5] = f;
        m[10] = (zf + zn) / (zn - zf);
        m[11] = -1.0f;
        m[14] = 2.0f * zf * zn / (zn - zf);
    }
    static void look_at(float *m, const float *e, float tx, float ty, float tz)
    {
        float f[3] = {tx - e[0], ty - e[1], tz - e[2]};
        float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        for (float &v : f)
            v /= fl;
        float s[3] = {f[1] * 0.0f - f[2] * 1.0f, f[2] * 0.0f - f[0] * 0.0f, f[0] * 1.0f - f[1] * 0.0f};
        float sl = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        for (float &v : s)
            v /= sl;
        const float u[3] = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0]};
        ident(m);
        m[0] = s[0];
        m[4] = s[1];
        m[8] = s[2];
        m[1] = u[0];
        m[5] = u[1];
        m[9] = u[2];
        m[2] = -f[0];
        m[6] = -f[1];
        m[10] = -f[2];
        m[12] = -(s[0] * e[0] + s[1] * e[1] + s[2] * e[2]);
        m[13] = -(u[0] * e[0] + u[1] * e[1] + u[2] * e[2]);
        m[14] = f[0] * e[0] + f[1] * e[1] + f[2] * e[2];
    }

    static void style_size(int style, float &w, float &h, float &d)
    {
        h = 2.0f;
        switch (style)
        {
        case kPs5: w = 1.588f, d = 0.165f; break;              // 135 x 170 x 14 mm
        case kTile: w = 1.588f, d = 0.165f; break;            // v1.004: same case shape, a black band with the PS Play logo
        case kJewel: w = 2.24f, d = 0.17f; break;     // 142 x 125 x 10 mm
        case kClam: w = 1.42f, d = 0.22f; break;      // Mega Drive / Master System
        case kSmallBox: w = 1.80f, d = 0.55f; break;  // Game Boy
        case kHandheld: w = 1.55f, d = 0.30f; break;  // Game Gear
        default: w = 1.42f, d = 0.46f; break;         // NES / Atari 7800
        }
    }

    void draw_case(const Item &it, float off, bool reflection)
    {
        float w, h, d;
        style_size(it.style, w, h, d);
        // coverflow: centrale di fronte e avanzata, laterali ruotate e compattate
        const float a = std::fabs(off), sg = off < 0 ? -1.0f : 1.0f;
        const float t = std::min(a, 1.0f);
        float x, z, ang;
        // laterali a strati (ognuna piu' indietro della precedente): nessuna compenetrazione
        const float side = 0.5f * w + 0.75f;
        if (a < 1.0f)
        {
            x = off * side;
            z = (1.0f - t) * 1.2f - t * 0.35f;
            ang = -sg * t * 1.05f;
        }
        else
        {
            x = sg * (side + (a - 1.0f) * 0.60f);
            z = -0.35f - (a - 1.0f) * 0.55f;
            ang = -sg * 1.05f;
        }
        float model[16], tmp[16];
        ident(model);
        model[12] = x;
        model[13] = (h - 2.0f) * 0.5f; // v1.004: shorter objects (tiles) stand on the floor too
        model[14] = z;
        float rot[16];
        ident(rot);
        rot[0] = std::cos(ang);
        rot[2] = -std::sin(ang);
        rot[8] = std::sin(ang);
        rot[10] = std::cos(ang);
        mul(tmp, model, rot);
        // v1.005: the focused case grows (even more while dragging, via focus_grow_); items overall are larger
        float grow = 1.0f;
        if (a < 0.5f) grow = 1.0f + (0.5f - a) * 2.0f * (focus_grow_ - 1.0f); // peaks at the centre
        float sc[16];
        ident(sc);
        sc[0] = w * grow;
        sc[5] = h * grow;
        sc[10] = d * grow;
        mul(model, tmp, sc);
        if (reflection)
        {
            // specchio rispetto al pavimento y = -1: T(0,-1) S(1,-1,1) T(0,1)
            float mir[16];
            ident(mir);
            mir[5] = -1.0f;
            mir[13] = -2.0f;
            mul(tmp, mir, model);
            for (int i = 0; i < 16; ++i)
                model[i] = tmp[i];
        }
        glUniformMatrix4fv(glGetUniformLocation(prog_, "model"), 1, GL_FALSE, model);
        glUniform1i(glGetUniformLocation(prog_, "refl"), reflection ? 1 : 0);
        glUniform1i(glGetUniformLocation(prog_, "style"), it.style);
        glUniform1i(glGetUniformLocation(prog_, "has_cover"), it.cover ? 1 : 0);
        glUniform3f(glGetUniformLocation(prog_, "spine"), it.spine[0], it.spine[1], it.spine[2]);
        glUniform1f(glGetUniformLocation(prog_, "dim"), 1.0f - std::min(a, 6.0f) * 0.09f);
        glUniform1i(glGetUniformLocation(prog_, "has_band"), it.band ? 1 : 0); // v1.004
        glUniform1i(glGetUniformLocation(prog_, "has_spine"), it.spine_tex ? 1 : 0); // v1.005
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, it.spine_tex);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, it.band);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, it.cover);
        glDrawArrays(GL_TRIANGLES, 0, 36);
    }

    void ensure_targets(int w, int h)
    {
        if (w == tw_ && h == th_)
            return;
        if (out_fbo_)
        {
            glDeleteFramebuffers(1, &ms_fbo_);
            glDeleteRenderbuffers(1, &ms_color_);
            glDeleteRenderbuffers(1, &ms_depth_);
            glDeleteFramebuffers(1, &out_fbo_);
            glDeleteTextures(1, &out_tex_);
        }
        // MSAA 4x; se il driver non accetta il framebuffer multicampionato, senza antialiasing
        for (int samples : {4, 0})
        {
            glGenRenderbuffers(1, &ms_color_);
            glBindRenderbuffer(GL_RENDERBUFFER, ms_color_);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
            glGenRenderbuffers(1, &ms_depth_);
            glBindRenderbuffer(GL_RENDERBUFFER, ms_depth_);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, w, h);
            glGenFramebuffers(1, &ms_fbo_);
            glBindFramebuffer(GL_FRAMEBUFFER, ms_fbo_);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, ms_color_);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, ms_depth_);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
                break;
            glDeleteFramebuffers(1, &ms_fbo_);
            glDeleteRenderbuffers(1, &ms_color_);
            glDeleteRenderbuffers(1, &ms_depth_);
            ms_fbo_ = ms_color_ = ms_depth_ = 0;
        }
        glGenTextures(1, &out_tex_);
        glBindTexture(GL_TEXTURE_2D, out_tex_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &out_fbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, out_fbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out_tex_, 0);
        tw_ = w;
        th_ = h;
    }

    bool build()
    {
        Saved s;
        // cubo unitario: pos(3) normale(3) uv(2) faccia(1)
        // facce: 0 fronte +z, 1 retro -z, 2 dorso -x, 3 lato +x, 4 sopra +y, 5 sotto -y
        std::vector<float> v;
        auto quad = [&](const float p[4][3], const float n[3], int face) {
            const float uv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
            const int idx[6] = {0, 1, 2, 0, 2, 3};
            for (int k : idx)
            {
                v.insert(v.end(), {p[k][0], p[k][1], p[k][2], n[0], n[1], n[2], uv[k][0], uv[k][1], static_cast<float>(face)});
            }
        };
        const float H = 0.5f;
        {
            const float p[4][3] = {{-H, -H, H}, {H, -H, H}, {H, H, H}, {-H, H, H}};
            const float n[3] = {0, 0, 1};
            quad(p, n, 0);
        }
        {
            const float p[4][3] = {{H, -H, -H}, {-H, -H, -H}, {-H, H, -H}, {H, H, -H}};
            const float n[3] = {0, 0, -1};
            quad(p, n, 1);
        }
        {
            const float p[4][3] = {{-H, -H, -H}, {-H, -H, H}, {-H, H, H}, {-H, H, -H}};
            const float n[3] = {-1, 0, 0};
            quad(p, n, 2);
        }
        {
            const float p[4][3] = {{H, -H, H}, {H, -H, -H}, {H, H, -H}, {H, H, H}};
            const float n[3] = {1, 0, 0};
            quad(p, n, 3);
        }
        {
            const float p[4][3] = {{-H, H, H}, {H, H, H}, {H, H, -H}, {-H, H, -H}};
            const float n[3] = {0, 1, 0};
            quad(p, n, 4);
        }
        {
            const float p[4][3] = {{-H, -H, -H}, {H, -H, -H}, {H, -H, H}, {-H, -H, H}};
            const float n[3] = {0, -1, 0};
            quad(p, n, 5);
        }
        glGenVertexArrays(1, &vao_);
        glBindVertexArray(vao_);
        glGenBuffers(1, &vbo_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(float)), v.data(), GL_STATIC_DRAW);
        const GLsizei stride = 9 * sizeof(float);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(6 * sizeof(float)));
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(8 * sizeof(float)));
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        static const char *kVS = R"GLSL(#version 300 es
layout(location=0) in vec3 a_pos; layout(location=1) in vec3 a_nrm; layout(location=2) in vec2 a_uv; layout(location=3) in float a_face;
uniform mat4 vp, model;
out vec3 p_w; out vec3 n_w; out vec2 uv; out vec3 lp; flat out int face;
void main(){
  vec4 w = model * vec4(a_pos, 1.0);
  p_w = w.xyz; n_w = mat3(model) * a_nrm; uv = a_uv; lp = a_pos; face = int(a_face + 0.5);
  gl_Position = vp * w;
}
)GLSL";
        static const char *kFS = R"GLSL(#version 300 es
precision highp float;
in vec3 p_w; in vec3 n_w; in vec2 uv; in vec3 lp; flat in int face; out vec4 o;
uniform sampler2D cover; uniform sampler2D band; uniform sampler2D spinet; uniform int has_cover, style, refl, has_band, has_spine; uniform vec3 spine, eye, light;
uniform float floorY, dim, time;
vec3 generated(vec2 t){                       // copertina generata: colore del sistema
  vec3 a = spine * 0.9 + 0.08, b = spine * 0.25;
  vec3 c = mix(a, b, t.y);
  c += 0.08 * step(0.5, fract((t.x + t.y) * 6.0));
  c = mix(c, vec3(0.95), smoothstep(0.66, 0.665, t.y) - smoothstep(0.74, 0.745, t.y));
  return c;
}
void main(){
  vec3 N = normalize(n_w);
  vec3 c; float gloss = 0.12;
  if (face == 0) {                                     // fronte: copertina
    vec2 t = uv;                                       // v = 0 in alto (riga 0 dell'immagine)
    if (style == 0) t.x = (t.x - 0.08) / 0.92;         // jewel: cerniera a sinistra
    c = has_cover == 1 ? texture(cover, clamp(t, 0.0, 1.0)).rgb : generated(t);
    if (style == 0) { c = uv.x < 0.08 ? vec3(0.05) + 0.06 * step(0.5, fract(uv.y * 40.0)) : c; gloss = 0.6; }
    if (style == 2 || style == 4) {                    // plastica: bordo nero intorno all'inserto
      float m = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
      c = m < 0.035 ? vec3(0.06) : c; gloss = 0.35;
    }
    if (style == 5) {                                  // PS5: blue rim, white header band + blue line, the cover below
      float m = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
      vec2 ct = vec2(uv.x, (uv.y - 0.15) / 0.85);
      vec3 art = has_cover == 1 ? texture(cover, clamp(ct, 0.0, 1.0)).rgb : generated(ct);
      c = uv.y < 0.15 ? vec3(0.93, 0.94, 0.96) : art;
      if (uv.y < 0.15 && has_band == 1) {             // v1.005: the PS5 logo, dark, on the white band
        float lg = texture(band, vec2(uv.x, uv.y / 0.15)).r;
        c = mix(c, vec3(0.06, 0.07, 0.10), smoothstep(0.35, 0.6, lg));
      }
      c = mix(c, vec3(0.16, 0.34, 0.86), smoothstep(0.142, 0.146, uv.y) - smoothstep(0.152, 0.156, uv.y));
      c = m < 0.028 ? vec3(0.20, 0.32, 0.86) : c;     // the plastic rim
      gloss = 0.55;
    }
    if (style == 6) {                                  // v1.004: PS Play function - PS5 case, BLACK band with the logo
      float m = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
      vec2 ct = vec2(uv.x, (uv.y - 0.15) / 0.85);
      /* v1.005 FIX: the Xbox function icons are WHITE on a TRANSPARENT background. Using .rgb directly filled the whole
       * cover white (white icon over white). Composite the icon using its ALPHA over a dark case colour so only the
       * glyph shows, centred, on a dark tile - like a real function case. */
      vec3 art;
      if (has_cover == 1) {
        vec4 ic = texture(cover, clamp(ct, 0.0, 1.0));
        vec3 dark = vec3(0.09, 0.10, 0.13);           // the dark case face behind the glyph
        art = mix(dark, ic.rgb, ic.a);                // show the white glyph only where the icon is opaque
      } else {
        art = generated(ct);
      }
      c = art;
      if (uv.y < 0.15) {                               // the black header band with the logo
        vec3 band_c = vec3(0.05);
        if (has_band == 1) { vec3 lg = texture(band, vec2(uv.x, uv.y / 0.15)).rgb; band_c = mix(band_c, vec3(0.96), smoothstep(0.35, 0.6, lg.r)); }
        c = band_c;
      }
      c = m < 0.028 ? vec3(0.20, 0.32, 0.86) : c;     // same blue plastic rim as the PS5 case
      gloss = 0.5;
    }
  } else if (face == 1) {                              // retro
    c = has_cover == 1 ? texture(cover, uv).rgb * 0.32 + 0.05 : spine * 0.3;
  } else if (style == 5) {                             // PS5 sides: translucent blue plastic, the spine shows the white insert
    c = face == 2 ? vec3(0.92, 0.93, 0.95) : vec3(0.22, 0.34, 0.85);
    if (face == 2) c = mix(c, vec3(0.16, 0.34, 0.86), smoothstep(0.13, 0.135, uv.y) - smoothstep(0.142, 0.147, uv.y));
    if (face == 2 && has_spine == 1) c = mix(c, vec3(0.07, 0.08, 0.12), texture(spinet, uv).a); // v1.005: PS5 logo + title
    gloss = 0.6;
  } else if (style == 6) {                             // PS Play case sides: blue plastic, black band on the spine
    c = face == 2 ? vec3(0.92, 0.93, 0.95) : vec3(0.22, 0.34, 0.85);
    if (face == 2) c = mix(c, vec3(0.05), smoothstep(0.13, 0.135, uv.y) - smoothstep(0.147, 0.152, uv.y));
    if (face == 2 && has_spine == 1) c = mix(c, vec3(0.07, 0.08, 0.12), texture(spinet, uv).a); // v1.005: PS5 logo + title
    gloss = 0.6;
  } else if (face == 2 || (face == 3 && (style == 1 || style == 3))) {  // dorso (e fianco stampato delle scatole)
    c = style == 0 ? vec3(0.07) : style == 2 || style == 4 ? vec3(0.08) : spine;
    float band = smoothstep(0.06, 0.07, uv.y) - smoothstep(0.19, 0.20, uv.y);   // fascia in alto
    c = mix(c, style == 0 || style == 2 || style == 4 ? spine : vec3(0.95), band);
  } else {                                             // lati, sopra, sotto
    c = style == 0 ? vec3(0.55, 0.58, 0.62) : style == 2 || style == 4 ? vec3(0.07) : spine * 0.75 + 0.1;
  }
  vec3 L = normalize(light), V = normalize(eye - p_w), H = normalize(L + V);
  float diff = max(dot(N, L), 0.0);
  vec3 col = c * (0.38 + 0.72 * diff) + gloss * pow(max(dot(N, H), 0.0), 48.0);
  col *= dim;
  float alpha = 1.0;
  if (refl == 1) {                                     // riflesso: sfuma allontanandosi dal pavimento
    float d = floorY - p_w.y;
    alpha = 0.30 * (1.0 - clamp(d / 1.1, 0.0, 1.0));
    col *= 0.8;
  }
  o = vec4(col, alpha);
}
)GLSL";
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
                err_ += log;
                glDeleteShader(sh);
                return 0;
            }
            return sh;
        };
        const GLuint vs = one(GL_VERTEX_SHADER, kVS), fs = one(GL_FRAGMENT_SHADER, kFS);
        if (vs && fs)
        {
            prog_ = glCreateProgram();
            glAttachShader(prog_, vs);
            glAttachShader(prog_, fs);
            glLinkProgram(prog_);
            GLint ok = 0;
            glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
            if (!ok)
            {
                err_ += "link failed";
                glDeleteProgram(prog_);
                prog_ = 0;
            }
        }
        if (vs)
            glDeleteShader(vs);
        if (fs)
            glDeleteShader(fs);
        return prog_ != 0;
    }

    std::string err_;
    int state_ = 0, tw_ = 0, th_ = 0;
    GLuint prog_ = 0, vao_ = 0, vbo_ = 0, ms_fbo_ = 0, ms_color_ = 0, ms_depth_ = 0, out_fbo_ = 0, out_tex_ = 0;
};

} // namespace case3d
} // namespace psplay
