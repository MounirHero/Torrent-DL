// PS Play Native GL v7.41 - console 3D stilizzate per la pagina degli emulatori.
// Modelli procedurali (parallelepipedi e cilindri colorati, nessun logo), disegnati in una
// riga: la console scelta al centro, piu' grande e in rotazione lenta; riflesso sul pavimento.
// Renderer OpenGL autonomo (MSAA 4x con ripiego), stato OpenGL salvato e ripristinato.
#pragma once

#include <GL/glcorearb.h>

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <map>
#include <string>
#include <vector>

namespace psplay
{
namespace console3d
{

class Row
{
  public:
    void set_decoder(bool (*d)(const std::string &, std::vector<std::uint8_t> &, int &, int &)) { decode_ = d; } // v8.74
    const std::string &error() const { return err_; }

    // models: chiave del sistema ("psx","nes","gb","md","sms","gg","a7800","ps2") per ogni voce
    GLuint render(const std::vector<std::string> &models, float focus, int w, int h, float time)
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
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(prog_);
        float proj[16], view[16], vp[16];
        perspective(proj, 24.0f * 3.14159265f / 180.0f, static_cast<float>(w) / h, 0.5f, 80.0f);
        const float eye[3] = {0.0f, 3.2f, 13.5f};
        look_at(view, eye, 0.0f, 0.0f, 0.0f);
        mul(vp, proj, view);
        glUniformMatrix4fv(glGetUniformLocation(prog_, "vp"), 1, GL_FALSE, vp);
        glUniform3f(glGetUniformLocation(prog_, "eye"), eye[0], eye[1], eye[2]);
        glUniform3f(glGetUniformLocation(prog_, "light"), -0.4f, 0.8f, 0.6f);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        const int n = static_cast<int>(models.size());
        // v9.32: loading a model (mesh + textures decoded up to 1024 px) is slow; the first frame used to load every
        // visible one (2.8 s frozen when the Emulators page opened). One new model per frame, nearest to the focus
        // first; the others appear in the next frames.
        {
            int pick = -1;
            float best = 1e9f;
            for (int i = 0; i < n; ++i)
            {
                const float a = std::fabs(static_cast<float>(i) - focus);
                if (a > 4.5f || meshes_.count(models[static_cast<std::size_t>(i)])) continue;
                if (a < best) { best = a; pick = i; }
            }
            if (pick >= 0) mesh(models[static_cast<std::size_t>(pick)]);
        }
        for (int pass = 0; pass < 2; ++pass) // 0 riflessi, 1 console
        {
            glDepthMask(pass == 1 ? GL_TRUE : GL_FALSE);
            for (int i = 0; i < n; ++i)
            {
                const float off = static_cast<float>(i) - focus, a = std::fabs(off);
                if (a > 4.5f || !meshes_.count(models[static_cast<std::size_t>(i)])) // v9.32: not loaded yet
                    continue;
                const Mesh &m = mesh(models[static_cast<std::size_t>(i)]);
                const float t = std::min(a, 1.0f);
                const float sc = 1.0f - 0.38f * t;                       // la scelta e' piu' grande
                const float x = off * 3.5f - (off > 0 ? 1 : -1) * 0.45f * t;
                const float z = (1.0f - t) * 1.6f - a * 0.4f;
                const float spin = (1.0f - t) * time * 0.6f;               // piatto girevole
                const float ang = spin + (off > 0 ? -0.5f : 0.5f) * t;    // laterali verso il centro
                float model[16];
                compose(model, x, 0.0f, z, ang, sc * m.fit);
                if (pass == 0)
                {
                    float mir[16], tmp[16];
                    ident(mir);
                    mir[5] = -1.0f;
                    mul(tmp, mir, model);
                    for (int k = 0; k < 16; ++k)
                        model[k] = tmp[k];
                }
                glUniformMatrix4fv(glGetUniformLocation(prog_, "model"), 1, GL_FALSE, model);
                glUniform1i(glGetUniformLocation(prog_, "refl"), pass == 0);
                glUniform1f(glGetUniformLocation(prog_, "dim"), 1.0f - std::min(a, 4.0f) * 0.12f);
                for (const Part &p : m.parts) // v8.74: parts with their texture
                {
                    glUniform1i(glGetUniformLocation(prog_, "use_tex"), p.tex ? 1 : 0);
                    if (p.tex) { glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p.tex); }
                    glBindVertexArray(p.vao);
                    if (p.indexed) { glVertexAttrib3f(2, p.fac[0], p.fac[1], p.fac[2]); glDrawElements(GL_TRIANGLES, p.count, GL_UNSIGNED_INT, nullptr); }
                    else glDrawArrays(GL_TRIANGLES, 0, p.count);
                }
                glBindTexture(GL_TEXTURE_2D, 0);
            }
        }
        glDepthMask(GL_TRUE);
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
    struct Part // v8.74: one material of a model
    {
        GLuint vao = 0, vbo = 0, ebo = 0, tex = 0;
        GLsizei count = 0;
        bool indexed = false;
        float fac[3] = {1, 1, 1};
    };
    struct Mesh
    {
        std::vector<Part> parts;
        float fit = 1.0f;
    };
    typedef bool (*Decoder)(const std::string &path, std::vector<std::uint8_t> &rgba, int &w, int &h);
    Decoder decode_ = nullptr;
    std::map<std::string, GLuint> textures_;
    struct Saved
    {
        GLint fbo = 0, rfbo = 0, prog = 0, vao = 0, vp[4] = {0, 0, 0, 0}, src = 0, dst = 0, sa = 0, da = 0;
        GLboolean blend, depth, scissor, cull, dmask;
        GLfloat clear[4];
        Saved()
        {
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfbo);
            glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
            glGetIntegerv(GL_VIEWPORT, vp);
            glGetIntegerv(GL_BLEND_SRC_RGB, &src);
            glGetIntegerv(GL_BLEND_DST_RGB, &dst);
            glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa);
            glGetIntegerv(GL_BLEND_DST_ALPHA, &da);
            glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
            glGetBooleanv(GL_DEPTH_WRITEMASK, &dmask);
            blend = glIsEnabled(GL_BLEND);
            depth = glIsEnabled(GL_DEPTH_TEST);
            scissor = glIsEnabled(GL_SCISSOR_TEST);
            cull = glIsEnabled(GL_CULL_FACE);
        }
        ~Saved()
        {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(fbo));
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(rfbo));
            glUseProgram(static_cast<GLuint>(prog));
            glBindVertexArray(static_cast<GLuint>(vao));
            glViewport(vp[0], vp[1], vp[2], vp[3]);
            glBlendFuncSeparate(static_cast<GLenum>(src), static_cast<GLenum>(dst), static_cast<GLenum>(sa), static_cast<GLenum>(da));
            glClearColor(clear[0], clear[1], clear[2], clear[3]);
            glDepthMask(dmask);
            blend ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
            depth ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
            scissor ? glEnable(GL_SCISSOR_TEST) : glDisable(GL_SCISSOR_TEST);
            cull ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
        }
    };

    // ---------------- matrici (colonna principale)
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
                float s = 0;
                for (int k = 0; k < 4; ++k)
                    s += a[k * 4 + rr] * b[c * 4 + k];
                t[c * 4 + rr] = s;
            }
        for (int i = 0; i < 16; ++i)
            r[i] = t[i];
    }
    static void perspective(float *m, float fovy, float asp, float zn, float zf)
    {
        const float f = 1.0f / std::tan(fovy * 0.5f);
        for (int i = 0; i < 16; ++i)
            m[i] = 0;
        m[0] = f / asp;
        m[5] = f;
        m[10] = (zf + zn) / (zn - zf);
        m[11] = -1;
        m[14] = 2 * zf * zn / (zn - zf);
    }
    static void look_at(float *m, const float *e, float tx, float ty, float tz)
    {
        float f[3] = {tx - e[0], ty - e[1], tz - e[2]};
        const float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        for (float &v : f)
            v /= fl;
        float s[3] = {-f[2], 0.0f, f[0]};
        const float sl = std::sqrt(s[0] * s[0] + s[2] * s[2]);
        s[0] /= sl;
        s[2] /= sl;
        const float u[3] = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0]};
        ident(m);
        m[0] = s[0], m[4] = s[1], m[8] = s[2];
        m[1] = u[0], m[5] = u[1], m[9] = u[2];
        m[2] = -f[0], m[6] = -f[1], m[10] = -f[2];
        m[12] = -(s[0] * e[0] + s[1] * e[1] + s[2] * e[2]);
        m[13] = -(u[0] * e[0] + u[1] * e[1] + u[2] * e[2]);
        m[14] = f[0] * e[0] + f[1] * e[1] + f[2] * e[2];
    }
    static void compose(float *m, float x, float y, float z, float ang, float sc)
    {
        ident(m);
        const float c = std::cos(ang), s = std::sin(ang);
        m[0] = c * sc, m[2] = -s * sc;
        m[5] = sc;
        m[8] = s * sc, m[10] = c * sc;
        m[12] = x, m[13] = y, m[14] = z;
    }

    // ---------------- geometria: vertici (pos, normale, colore)
    struct Builder
    {
        std::vector<float> v;
        void tri(const float *a, const float *b, const float *c, const float *n, const float *col)
        {
            for (const float *p : {a, b, c})
                v.insert(v.end(), {p[0], p[1], p[2], n[0], n[1], n[2], col[0], col[1], col[2]});
        }
        void quad(const float *a, const float *b, const float *c, const float *d, const float *n, const float *col)
        {
            tri(a, b, c, n, col);
            tri(a, c, d, n, col);
        }
        // v8.73: triangle with one normal per vertex (smooth shading on curved parts)
        void tri_n(const float *a, const float *b, const float *c, const float *na, const float *nb, const float *nc, const float *col)
        {
            v.insert(v.end(), {a[0], a[1], a[2], na[0], na[1], na[2], col[0], col[1], col[2]});
            v.insert(v.end(), {b[0], b[1], b[2], nb[0], nb[1], nb[2], col[0], col[1], col[2]});
            v.insert(v.end(), {c[0], c[1], c[2], nc[0], nc[1], nc[2], col[0], col[1], col[2]});
        }
        // v8.73: box with rounded edges (radius rad) and smooth normals; same placement as box()
        void rbox(float cx, float cy, float cz, float sx, float sy, float sz, float rad, float r, float g, float b, int m = 4)
        {
            const float col[3] = {r, g, b};
            const float h[3] = {sx / 2, sy / 2, sz / 2};
            rad = std::max(0.0f, std::min(rad, std::min(h[0], std::min(h[1], h[2])) * 0.95f));
            const float in[3] = {h[0] - rad, h[1] - rad, h[2] - rad};
            auto coords = [&](int ax) { // more points where the edge bends
                std::vector<float> c;
                for (int k = m; k >= 0; --k) c.push_back(-(in[ax] + rad * std::sin(1.5707963f * k / m)));
                for (int k = 0; k <= m; ++k) c.push_back(in[ax] + rad * std::sin(1.5707963f * k / m));
                return c;
            };
            auto map = [&](const float *q, float *p, float *n) {
                float d[3], l = 0;
                for (int i = 0; i < 3; ++i) { const float cl = std::max(-in[i], std::min(in[i], q[i])); d[i] = q[i] - cl; l += d[i] * d[i]; }
                l = std::sqrt(l);
                for (int i = 0; i < 3; ++i)
                {
                    const float cl = q[i] - d[i];
                    n[i] = l > 1e-6f ? d[i] / l : 0.0f;
                    p[i] = cl + (l > 1e-6f ? d[i] / l * rad : 0.0f);
                }
            };
            const float ctr[3] = {cx, cy, cz};
            for (int a = 0; a < 3; ++a)
                for (int sg = -1; sg <= 1; sg += 2)
                {
                    const int b1 = (a + 1) % 3, b2 = (a + 2) % 3;
                    const std::vector<float> U = coords(b1), V = coords(b2);
                    for (std::size_t i = 0; i + 1 < U.size(); ++i)
                        for (std::size_t j = 0; j + 1 < V.size(); ++j)
                        {
                            const float uu[4] = {U[i], U[i + 1], U[i + 1], U[i]}, vv[4] = {V[j], V[j], V[j + 1], V[j + 1]};
                            float P[4][3], N[4][3];
                            for (int k = 0; k < 4; ++k)
                            {
                                float q[3];
                                q[a] = sg * h[a]; q[b1] = uu[k]; q[b2] = vv[k];
                                map(q, P[k], N[k]);
                                for (int t = 0; t < 3; ++t) P[k][t] += ctr[t];
                            }
                            if (sg > 0) { tri_n(P[0], P[1], P[2], N[0], N[1], N[2], col); tri_n(P[0], P[2], P[3], N[0], N[2], N[3], col); }
                            else { tri_n(P[0], P[2], P[1], N[0], N[2], N[1], col); tri_n(P[0], P[3], P[2], N[0], N[3], N[2], col); }
                        }
                }
        }
        // parallelepipedo: centro, dimensioni, colore (la base poggia a y = cy - sy/2)
        void box(float cx, float cy, float cz, float sx, float sy, float sz, float r, float g, float b)
        {
            const float col[3] = {r, g, b};
            const float x0 = cx - sx / 2, x1 = cx + sx / 2, y0 = cy - sy / 2, y1 = cy + sy / 2, z0 = cz - sz / 2, z1 = cz + sz / 2;
            const float p[8][3] = {{x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
                                   {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}};
            const float nz1[3] = {0, 0, 1}, nz0[3] = {0, 0, -1}, nx1[3] = {1, 0, 0}, nx0[3] = {-1, 0, 0}, ny1[3] = {0, 1, 0}, ny0[3] = {0, -1, 0};
            quad(p[4], p[5], p[6], p[7], nz1, col);
            quad(p[1], p[0], p[3], p[2], nz0, col);
            quad(p[5], p[1], p[2], p[6], nx1, col);
            quad(p[0], p[4], p[7], p[3], nx0, col);
            quad(p[7], p[6], p[2], p[3], ny1, col);
            quad(p[0], p[1], p[5], p[4], ny0, col);
        }
        // cilindro: asse y (axis 0) oppure asse z (axis 1, rivolto verso chi guarda)
        void cyl(float cx, float cy, float cz, float rad, float len, int axis, float r, float g, float b, int seg = 28)
        {
            const float col[3] = {r, g, b};
            for (int i = 0; i < seg; ++i)
            {
                const float a0 = 6.2831853f * i / seg, a1 = 6.2831853f * (i + 1) / seg;
                const float c0 = std::cos(a0) * rad, s0 = std::sin(a0) * rad, c1 = std::cos(a1) * rad, s1 = std::sin(a1) * rad;
                if (axis == 0)
                {
                    const float y0 = cy - len / 2, y1 = cy + len / 2;
                    const float A[3] = {cx + c0, y0, cz + s0}, B[3] = {cx + c1, y0, cz + s1}, C[3] = {cx + c1, y1, cz + s1}, D[3] = {cx + c0, y1, cz + s0};
                    const float n[3] = {std::cos((a0 + a1) / 2), 0, std::sin((a0 + a1) / 2)};
                    quad(A, D, C, B, n, col);
                    const float top[3] = {cx, y1, cz}, up[3] = {0, 1, 0};
                    tri(top, C, D, up, col);
                }
                else
                {
                    const float z0 = cz - len / 2, z1 = cz + len / 2;
                    const float A[3] = {cx + c0, cy + s0, z0}, B[3] = {cx + c1, cy + s1, z0}, C[3] = {cx + c1, cy + s1, z1}, D[3] = {cx + c0, cy + s0, z1};
                    const float n[3] = {std::cos((a0 + a1) / 2), std::sin((a0 + a1) / 2), 0};
                    quad(A, B, C, D, n, col);
                    const float front[3] = {cx, cy, z1}, fz[3] = {0, 0, 1};
                    tri(front, D, C, fz, col);
                }
            }
        }
    };

    // v8.73: models rebuilt with rounded boxes and real details; y up, z towards the viewer, front at +depth/2
    static void pad_dpad(Builder &b, float x, float y, float z, float s, float r, float g, float bl, bool flat = true)
    {
        if (flat) { b.rbox(x, y, z, s, 0.03f, s * 0.32f, 0.01f, r, g, bl, 2); b.rbox(x, y, z, s * 0.32f, 0.03f, s, 0.01f, r, g, bl, 2); }
        else { b.rbox(x, y, z, s, s * 0.32f, 0.03f, 0.01f, r, g, bl, 2); b.rbox(x, y, z, s * 0.32f, s, 0.03f, 0.01f, r, g, bl, 2); }
    }
    static void model_of(const std::string &k, Builder &b, float &fit)
    {
        fit = 1.0f;
        if (k == "psx") // light grey, round disc lid with groove, three buttons, front ports, logo colours, pad in front
        {
            fit = 0.95f;
            b.rbox(0, 0.25f, 0, 2.7f, 0.5f, 1.95f, 0.1f, 0.77f, 0.77f, 0.80f);
            b.cyl(-0.42f, 0.502f, -0.05f, 0.76f, 0.012f, 0, 0.55f, 0.55f, 0.58f, 48);
            b.cyl(-0.42f, 0.51f, -0.05f, 0.72f, 0.03f, 0, 0.72f, 0.72f, 0.75f, 48);
            b.cyl(-0.42f, 0.53f, -0.05f, 0.1f, 0.02f, 0, 0.6f, 0.6f, 0.64f);
            b.cyl(0.85f, 0.52f, -0.35f, 0.17f, 0.05f, 0, 0.64f, 0.64f, 0.68f, 36);
            b.rbox(0.62f, 0.515f, 0.42f, 0.24f, 0.04f, 0.15f, 0.03f, 0.58f, 0.58f, 0.62f, 3);
            b.rbox(1.02f, 0.515f, 0.42f, 0.24f, 0.04f, 0.15f, 0.03f, 0.58f, 0.58f, 0.62f, 3);
            b.cyl(0.82f, 0.505f, 0.66f, 0.028f, 0.02f, 0, 0.2f, 0.95f, 0.35f);
            for (int i = 0; i < 7; ++i) b.box(0.45f + i * 0.11f, 0.503f, -0.72f, 0.045f, 0.01f, 0.32f, 0.5f, 0.5f, 0.53f);
            const float lc[4][3] = {{0.85f, 0.15f, 0.15f}, {0.95f, 0.75f, 0.1f}, {0.15f, 0.65f, 0.3f}, {0.15f, 0.35f, 0.8f}};
            for (int i = 0; i < 4; ++i) b.box(1.0f + (i % 2) * 0.09f, 0.506f, -0.05f + (i / 2) * 0.09f, 0.08f, 0.01f, 0.08f, lc[i][0], lc[i][1], lc[i][2]);
            for (int sd = -1; sd <= 1; sd += 2)
            {
                b.rbox(sd * 0.55f, 0.19f, 0.985f, 0.46f, 0.13f, 0.04f, 0.03f, 0.2f, 0.2f, 0.22f, 3);
                b.rbox(sd * 0.55f, 0.36f, 0.985f, 0.38f, 0.05f, 0.03f, 0.015f, 0.14f, 0.14f, 0.16f, 2);
            }
            // controller
            b.rbox(1.15f, 0.08f, 1.55f, 0.9f, 0.12f, 0.36f, 0.06f, 0.70f, 0.70f, 0.73f, 3);
            b.rbox(0.82f, 0.075f, 1.74f, 0.22f, 0.11f, 0.36f, 0.09f, 0.70f, 0.70f, 0.73f, 3);
            b.rbox(1.48f, 0.075f, 1.74f, 0.22f, 0.11f, 0.36f, 0.09f, 0.70f, 0.70f, 0.73f, 3);
            pad_dpad(b, 0.9f, 0.145f, 1.55f, 0.16f, 0.25f, 0.25f, 0.28f);
            const float bc[4][3] = {{0.15f, 0.65f, 0.3f}, {0.85f, 0.15f, 0.15f}, {0.15f, 0.35f, 0.8f}, {0.85f, 0.3f, 0.65f}};
            const float bp[4][2] = {{1.4f, 1.48f}, {1.47f, 1.55f}, {1.4f, 1.62f}, {1.33f, 1.55f}};
            for (int i = 0; i < 4; ++i) b.cyl(bp[i][0], 0.145f, bp[i][1], 0.035f, 0.025f, 0, bc[i][0], bc[i][1], bc[i][2], 16);
        }
        else if (k == "nes") // grey box, ridged top, dark lower band, flip door with ribs, red LED, ports, pad
        {
            fit = 0.95f;
            b.rbox(0, 0.42f, 0, 2.5f, 0.84f, 2.1f, 0.06f, 0.74f, 0.73f, 0.71f);
            b.rbox(0, 0.85f, -0.5f, 2.42f, 0.04f, 1.0f, 0.02f, 0.62f, 0.61f, 0.60f, 2);
            for (int i = 0; i < 9; ++i) b.box(0, 0.872f, -0.95f + i * 0.11f, 2.3f, 0.012f, 0.03f, 0.55f, 0.54f, 0.53f);
            b.rbox(0, 0.2f, 1.04f, 2.48f, 0.4f, 0.06f, 0.02f, 0.30f, 0.30f, 0.32f, 2);
            b.rbox(0.35f, 0.62f, 1.06f, 1.35f, 0.36f, 0.05f, 0.02f, 0.66f, 0.65f, 0.64f, 2);
            for (int i = 0; i < 5; ++i) b.box(0.35f, 0.5f + i * 0.055f, 1.088f, 1.2f, 0.012f, 0.012f, 0.56f, 0.55f, 0.54f);
            b.rbox(-0.95f, 0.22f, 1.085f, 0.24f, 0.11f, 0.04f, 0.02f, 0.78f, 0.77f, 0.76f, 2);
            b.rbox(-0.62f, 0.22f, 1.085f, 0.24f, 0.11f, 0.04f, 0.02f, 0.78f, 0.77f, 0.76f, 2);
            b.cyl(-1.15f, 0.22f, 1.08f, 0.025f, 0.02f, 1, 0.95f, 0.15f, 0.12f);
            b.rbox(0.55f, 0.18f, 1.085f, 0.3f, 0.13f, 0.03f, 0.02f, 0.1f, 0.1f, 0.1f, 2);
            b.rbox(0.95f, 0.18f, 1.085f, 0.3f, 0.13f, 0.03f, 0.02f, 0.1f, 0.1f, 0.1f, 2);
            // controller
            b.rbox(1.1f, 0.05f, 1.62f, 0.95f, 0.08f, 0.42f, 0.03f, 0.78f, 0.77f, 0.76f, 2);
            b.rbox(1.1f, 0.093f, 1.62f, 0.88f, 0.01f, 0.36f, 0.005f, 0.12f, 0.12f, 0.13f, 2);
            pad_dpad(b, 0.82f, 0.105f, 1.63f, 0.17f, 0.1f, 0.1f, 0.1f);
            b.cyl(1.32f, 0.11f, 1.67f, 0.045f, 0.03f, 0, 0.85f, 0.12f, 0.12f, 18);
            b.cyl(1.45f, 0.11f, 1.67f, 0.045f, 0.03f, 0, 0.85f, 0.12f, 0.12f, 18);
            b.rbox(1.05f, 0.1f, 1.67f, 0.07f, 0.02f, 0.03f, 0.01f, 0.25f, 0.25f, 0.27f, 2);
            b.rbox(1.15f, 0.1f, 1.67f, 0.07f, 0.02f, 0.03f, 0.01f, 0.25f, 0.25f, 0.27f, 2);
        }
        else if (k == "gb") // upright handheld: rounded body, bezel, screen, LED, D-pad, A/B, start/select, speaker, cartridge
        {
            fit = 1.15f;
            b.rbox(0, 0.95f, 0, 1.2f, 1.9f, 0.32f, 0.12f, 0.79f, 0.78f, 0.73f);
            b.rbox(0, 1.94f, -0.04f, 0.98f, 0.22f, 0.14f, 0.03f, 0.55f, 0.55f, 0.56f, 2);
            b.rbox(0, 1.38f, 0.165f, 0.98f, 0.82f, 0.03f, 0.07f, 0.33f, 0.34f, 0.40f, 3);
            b.rbox(0.03f, 1.38f, 0.18f, 0.6f, 0.56f, 0.015f, 0.01f, 0.55f, 0.66f, 0.29f, 2);
            b.cyl(-0.4f, 1.45f, 0.18f, 0.025f, 0.02f, 1, 0.95f, 0.15f, 0.12f);
            pad_dpad(b, -0.3f, 0.6f, 0.175f, 0.32f, 0.12f, 0.12f, 0.14f, false);
            b.cyl(0.26f, 0.55f, 0.175f, 0.09f, 0.06f, 1, 0.58f, 0.13f, 0.34f, 24);
            b.cyl(0.46f, 0.67f, 0.175f, 0.09f, 0.06f, 1, 0.58f, 0.13f, 0.34f, 24);
            b.rbox(-0.12f, 0.28f, 0.17f, 0.16f, 0.045f, 0.03f, 0.02f, 0.5f, 0.5f, 0.53f, 2);
            b.rbox(0.12f, 0.28f, 0.17f, 0.16f, 0.045f, 0.03f, 0.02f, 0.5f, 0.5f, 0.53f, 2);
            for (int i = 0; i < 6; ++i) b.rbox(0.28f + i * 0.06f, 0.2f + i * 0.02f, 0.165f, 0.025f, 0.22f, 0.02f, 0.01f, 0.35f, 0.35f, 0.36f, 2);
        }
        else if (k == "md") // black and low, round ring, inserted cartridge with label, gold plate, LED, 3-button pad
        {
            fit = 0.95f;
            b.rbox(0, 0.2f, 0, 2.7f, 0.4f, 1.9f, 0.08f, 0.07f, 0.07f, 0.08f);
            b.cyl(-0.2f, 0.44f, -0.05f, 0.74f, 0.1f, 0, 0.11f, 0.11f, 0.12f, 48);
            b.cyl(-0.2f, 0.5f, -0.05f, 0.56f, 0.04f, 0, 0.16f, 0.16f, 0.17f, 48);
            b.rbox(-0.2f, 0.72f, -0.05f, 0.86f, 0.42f, 0.16f, 0.03f, 0.13f, 0.13f, 0.14f, 3);
            b.rbox(-0.2f, 0.74f, 0.035f, 0.66f, 0.28f, 0.01f, 0.01f, 0.2f, 0.35f, 0.8f, 2);
            b.rbox(0.85f, 0.405f, 0.55f, 0.6f, 0.012f, 0.16f, 0.005f, 0.8f, 0.65f, 0.25f, 2);
            b.cyl(1.05f, 0.41f, 0.25f, 0.035f, 0.03f, 0, 0.9f, 0.15f, 0.1f);
            b.rbox(0, 0.12f, 0.955f, 2.5f, 0.06f, 0.02f, 0.01f, 0.2f, 0.2f, 0.22f, 2);
            // controller
            b.rbox(1.15f, 0.08f, 1.55f, 0.95f, 0.14f, 0.5f, 0.16f, 0.08f, 0.08f, 0.09f, 4);
            pad_dpad(b, 0.88f, 0.16f, 1.55f, 0.19f, 0.22f, 0.22f, 0.24f);
            for (int i = 0; i < 3; ++i) b.cyl(1.24f + i * 0.11f, 0.16f, 1.6f - i * 0.04f, 0.045f, 0.025f, 0, 0.25f, 0.25f, 0.27f, 18);
            b.rbox(1.12f, 0.155f, 1.42f, 0.09f, 0.02f, 0.04f, 0.01f, 0.25f, 0.25f, 0.27f, 2);
        }
        else if (k == "sms") // black and square, red stripe, inserted cartridge, pad
        {
            fit = 0.95f;
            b.rbox(0, 0.3f, 0, 2.6f, 0.6f, 1.8f, 0.05f, 0.08f, 0.08f, 0.09f);
            b.rbox(0, 0.13f, 0.9f, 2.58f, 0.22f, 0.04f, 0.02f, 0.75f, 0.12f, 0.12f, 2);
            b.rbox(0.2f, 0.75f, -0.2f, 1.0f, 0.34f, 0.14f, 0.02f, 0.1f, 0.1f, 0.11f, 3);
            b.rbox(0.2f, 0.78f, -0.125f, 0.8f, 0.22f, 0.01f, 0.01f, 0.92f, 0.92f, 0.92f, 2);
            b.rbox(-0.9f, 0.42f, 0.92f, 0.3f, 0.08f, 0.03f, 0.02f, 0.5f, 0.5f, 0.52f, 2);
            b.rbox(-0.5f, 0.42f, 0.92f, 0.3f, 0.08f, 0.03f, 0.02f, 0.5f, 0.5f, 0.52f, 2);
            // controller
            b.rbox(1.1f, 0.06f, 1.5f, 0.85f, 0.1f, 0.38f, 0.03f, 0.08f, 0.08f, 0.09f, 2);
            pad_dpad(b, 0.86f, 0.12f, 1.5f, 0.17f, 0.3f, 0.3f, 0.32f);
            b.cyl(1.28f, 0.12f, 1.52f, 0.045f, 0.03f, 0, 0.55f, 0.55f, 0.58f, 18);
            b.cyl(1.42f, 0.12f, 1.52f, 0.045f, 0.03f, 0, 0.55f, 0.55f, 0.58f, 18);
        }
        else if (k == "gg") // horizontal black handheld, round ends, screen with bezel, speaker, blue buttons
        {
            fit = 1.05f;
            b.rbox(0, 0.6f, 0, 1.7f, 1.2f, 0.34f, 0.06f, 0.08f, 0.08f, 0.09f);
            b.cyl(-0.85f, 0.6f, 0, 0.6f, 0.34f, 1, 0.08f, 0.08f, 0.09f, 40);
            b.cyl(0.85f, 0.6f, 0, 0.6f, 0.34f, 1, 0.08f, 0.08f, 0.09f, 40);
            b.rbox(0, 0.62f, 0.175f, 1.1f, 0.85f, 0.03f, 0.06f, 0.2f, 0.2f, 0.22f, 3);
            b.rbox(0, 0.62f, 0.19f, 0.8f, 0.62f, 0.015f, 0.01f, 0.15f, 0.35f, 0.45f, 2);
            pad_dpad(b, -1.0f, 0.62f, 0.19f, 0.36f, 0.22f, 0.22f, 0.24f, false);
            b.cyl(0.92f, 0.55f, 0.19f, 0.1f, 0.06f, 1, 0.15f, 0.3f, 0.78f, 24);
            b.cyl(1.15f, 0.7f, 0.19f, 0.1f, 0.06f, 1, 0.15f, 0.3f, 0.78f, 24);
            b.cyl(1.05f, 0.95f, 0.19f, 0.05f, 0.04f, 1, 0.15f, 0.3f, 0.78f, 16);
            for (int i = 0; i < 4; ++i) b.rbox(1.0f + i * 0.06f, 0.28f, 0.175f, 0.025f, 0.16f, 0.02f, 0.01f, 0.2f, 0.2f, 0.22f, 2);
        }
        else if (k == "a7800") // black wedge, silver band, three switches, joystick
        {
            fit = 0.95f;
            b.rbox(0, 0.25f, 0, 2.6f, 0.5f, 2.0f, 0.06f, 0.07f, 0.07f, 0.08f);
            b.rbox(0, 0.52f, 0.2f, 2.58f, 0.05f, 1.4f, 0.02f, 0.78f, 0.78f, 0.81f, 2);
            b.rbox(0, 0.56f, -0.55f, 1.0f, 0.05f, 0.4f, 0.02f, 0.03f, 0.03f, 0.03f, 2);
            for (int i = 0; i < 3; ++i) b.rbox(-0.6f + i * 0.6f, 0.57f, 0.55f, 0.3f, 0.07f, 0.14f, 0.02f, 0.2f, 0.2f, 0.22f, 2);
            // joystick
            b.rbox(1.15f, 0.08f, 1.5f, 0.42f, 0.14f, 0.5f, 0.05f, 0.07f, 0.07f, 0.08f, 3);
            b.cyl(1.15f, 0.33f, 1.5f, 0.05f, 0.36f, 0, 0.12f, 0.12f, 0.13f, 18);
            b.cyl(1.15f, 0.53f, 1.5f, 0.08f, 0.06f, 0, 0.12f, 0.12f, 0.13f, 24);
            b.rbox(0.98f, 0.17f, 1.42f, 0.08f, 0.05f, 0.1f, 0.02f, 0.8f, 0.15f, 0.12f, 2);
        }
        else // "ps2": thin black layers, blue logo and LED, DualShock 2
        {
            fit = 0.95f;
            b.rbox(0, 0.22f, 0, 2.8f, 0.44f, 2.0f, 0.05f, 0.06f, 0.06f, 0.08f);
            for (int i = 0; i < 3; ++i) b.box(0, 0.08f + i * 0.14f, 1.005f, 2.8f, 0.02f, 0.02f, 0.18f, 0.18f, 0.22f);
            b.rbox(-0.6f, 0.34f, 1.01f, 1.4f, 0.08f, 0.02f, 0.01f, 0.12f, 0.12f, 0.15f, 2);
            b.cyl(1.15f, 0.3f, 1.01f, 0.05f, 0.02f, 1, 0.2f, 0.5f, 0.9f);
            b.rbox(0.9f, 0.445f, -0.3f, 0.5f, 0.01f, 0.16f, 0.005f, 0.2f, 0.35f, 0.75f, 2);
            b.rbox(1.15f, 0.08f, 1.55f, 0.9f, 0.13f, 0.36f, 0.06f, 0.07f, 0.07f, 0.08f, 3);
            b.rbox(0.82f, 0.075f, 1.74f, 0.22f, 0.12f, 0.36f, 0.09f, 0.07f, 0.07f, 0.08f, 3);
            b.rbox(1.48f, 0.075f, 1.74f, 0.22f, 0.12f, 0.36f, 0.09f, 0.07f, 0.07f, 0.08f, 3);
            b.cyl(1.0f, 0.16f, 1.68f, 0.06f, 0.04f, 0, 0.2f, 0.2f, 0.22f, 18);
            b.cyl(1.3f, 0.16f, 1.68f, 0.06f, 0.04f, 0, 0.2f, 0.2f, 0.22f, 18);
        }
    }

    // v8.74: the user's models (assets/models/<key>.p3m, made by tools/models/glb2p3m.py)
    static bool read_all(const std::string &path, std::vector<std::uint8_t> &out)
    {
        // v8.75: fopen, not ::open - /app0/assets paths are redirected to <root>/appassets only through the wrapped fopen
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (sz <= 0) { std::fclose(f); return false; }
        out.resize(static_cast<std::size_t>(sz));
        const std::size_t got = std::fread(out.data(), 1, out.size(), f);
        std::fclose(f);
        return got == out.size();
    }
    GLuint texture_of(const std::string &path)
    {
        auto it = textures_.find(path);
        if (it != textures_.end()) return it->second;
        GLuint t = 0;
        std::vector<std::uint8_t> px;
        int w = 0, h = 0;
        if (decode_ && decode_(path, px, w, h) && w > 0 && h > 0 && px.size() >= static_cast<std::size_t>(w) * h * 4)
        {
            glGenTextures(1, &t);
            glBindTexture(GL_TEXTURE_2D, t);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        return textures_[path] = t;
    }
    bool load_p3m(const std::string &key, Mesh &m)
    {
        const std::string dir = "/app0/assets/models/";
        std::vector<std::uint8_t> b;
        if (!read_all(dir + key + ".p3m", b) || b.size() < 8 || std::memcmp(b.data(), "P3M1", 4) != 0) return false;
        std::uint32_t nsub = 0;
        std::memcpy(&nsub, b.data() + 4, 4);
        struct Hd { std::uint32_t nv, ni; float fac[4]; char tex[64]; };
        static_assert(sizeof(Hd) == 88, "p3m header");
        std::size_t o = 8;
        if (nsub == 0 || nsub > 256 || b.size() < o + nsub * sizeof(Hd)) return false;
        std::vector<Hd> hd(nsub);
        std::memcpy(hd.data(), b.data() + o, nsub * sizeof(Hd));
        o += nsub * sizeof(Hd);
        for (const Hd &h : hd)
        {
            const std::size_t vb = static_cast<std::size_t>(h.nv) * 8 * sizeof(float), ib = static_cast<std::size_t>(h.ni) * 4;
            if (o + vb + ib > b.size()) return false;
            Part p;
            p.indexed = true;
            p.count = static_cast<GLsizei>(h.ni);
            for (int c = 0; c < 3; ++c) p.fac[c] = h.fac[c];
            glGenVertexArrays(1, &p.vao);
            glBindVertexArray(p.vao);
            glGenBuffers(1, &p.vbo);
            glBindBuffer(GL_ARRAY_BUFFER, p.vbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vb), b.data() + o, GL_STATIC_DRAW);
            const GLsizei st = 8 * sizeof(float);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void *>(0));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void *>(3 * sizeof(float)));
            glDisableVertexAttribArray(2); // material colour comes as a constant attribute
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void *>(6 * sizeof(float)));
            glGenBuffers(1, &p.ebo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, p.ebo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(ib), b.data() + o + vb, GL_STATIC_DRAW);
            glBindVertexArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
            o += vb + ib;
            const std::string tex(h.tex, strnlen(h.tex, sizeof(h.tex)));
            if (!tex.empty()) p.tex = texture_of(dir + tex);
            m.parts.push_back(p);
        }
        m.fit = key == "gb" ? 1.15f : 1.0f;
        return true;
    }
    const Mesh &mesh(const std::string &k)
    {
        auto it = meshes_.find(k);
        if (it != meshes_.end())
            return it->second;
        {
            Mesh pm; // v8.74: the user's model when there is one (unknown keys use the PS2 model, as the built ones do)
            static const char *kBuilt[] = {"ps3", "ps2", "psx", "nes", "gb", "md", "sms", "gg", "a7800", "retroarch"}; // v1.005: +ps2, +retroarch (user models) (was forced to PS2)
            bool known = false;
            for (const char *x : kBuilt) if (k == x) known = true;
            if (load_p3m(known ? k : std::string("ps2"), pm)) return meshes_[k] = pm;
        }
        Builder b;
        Mesh m;
        Part part;
        model_of(k, b, m.fit);
        glGenVertexArrays(1, &part.vao);
        glBindVertexArray(part.vao);
        glGenBuffers(1, &part.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, part.vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(b.v.size() * sizeof(float)), b.v.data(), GL_STATIC_DRAW);
        const GLsizei st = 9 * sizeof(float);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void *>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void *>(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void *>(6 * sizeof(float)));
        glDisableVertexAttribArray(3);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        part.count = static_cast<GLsizei>(b.v.size() / 9);
        m.parts.push_back(part);
        return meshes_[k] = m;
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
        glGenFramebuffers(1, &out_fbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, out_fbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out_tex_, 0);
        tw_ = w;
        th_ = h;
    }

    bool build()
    {
        Saved s;
        static const char *kVS = R"GLSL(#version 300 es
layout(location=0) in vec3 a_pos; layout(location=1) in vec3 a_nrm; layout(location=2) in vec3 a_col; layout(location=3) in vec2 a_uv;
uniform mat4 vp, model; out vec3 p_w; out vec3 n_w; out vec3 col; out vec2 uv;
void main(){ vec4 w = model * vec4(a_pos, 1.0); p_w = w.xyz; n_w = mat3(model) * a_nrm; col = a_col; uv = a_uv; gl_Position = vp * w; }
)GLSL";
        static const char *kFS = R"GLSL(#version 300 es
precision highp float;
in vec3 p_w; in vec3 n_w; in vec3 col; in vec2 uv; out vec4 o;
uniform vec3 eye, light; uniform int refl; uniform float dim; uniform int use_tex; uniform sampler2D tex;
void main(){
  vec3 N = normalize(n_w), L = normalize(light), V = normalize(eye - p_w), H = normalize(L + V);
  if (refl == 1) N.y = -N.y;
  float diff = max(dot(N, L), 0.0);
  vec3 base = use_tex == 1 ? col * texture(tex, uv).rgb : col;   // v8.74: textured models
  vec3 c = base * (0.32 + 0.78 * diff) + 0.22 * pow(max(dot(N, H), 0.0), 40.0);
  c += 0.06 * (1.0 - abs(N.y)) * vec3(0.4, 0.5, 0.7);      // luce d'ambiente fredda sui lati
  c *= dim;
  float a = 1.0;
  if (refl == 1) { a = 0.28 * (1.0 - clamp(-p_w.y / 1.2, 0.0, 1.0)); c *= 0.8; }
  o = vec4(c, a);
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
    GLuint prog_ = 0, ms_fbo_ = 0, ms_color_ = 0, ms_depth_ = 0, out_fbo_ = 0, out_tex_ = 0;
    std::map<std::string, Mesh> meshes_;
};

} // namespace console3d
} // namespace psplay
