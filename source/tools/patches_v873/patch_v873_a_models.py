# v8.73 (a): better 3D console models on the Emulators page.
#  - New primitive rbox(): a box with rounded edges and smooth per-vertex normals (the coordinates crowd where the surface
#    bends, so curves are smooth with few triangles); light now runs along the edges like on real plastic.
#  - All 8 models rebuilt with it and with real details: PS1 (disc lid with groove, open/power/reset, LED, ports, memory
#    slots, logo colours, vents, controller), NES (ridged top, flip door with ribs, LED, ports, controller), Game Boy (big
#    rounded corner, bezel, LED, D-pad, A/B, start/select, speaker slots, cartridge on top), Mega Drive (ring, inserted
#    cartridge with label, gold plate, LED, 3-button pad), Master System (red stripe, inserted cartridge, pad), Game Gear
#    (rounded ends, screen, speaker, start), Atari 7800 (silver band, switches, joystick), PS2 (layers, logo, pad).
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/psplay/console3d.hpp')
s = rep(s, '''        void quad(const float *a, const float *b, const float *c, const float *d, const float *n, const float *col)
        {
            tri(a, b, c, n, col);
            tri(a, c, d, n, col);
        }''', '''        void quad(const float *a, const float *b, const float *c, const float *d, const float *n, const float *col)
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
        }''')
a = s.index('    static void model_of(const std::string &k, Builder &b, float &fit)')
end_marker = '''            b.cyl(1.15f, 0.3f, 1.01f, 0.05f, 0.02f, 1, 0.2f, 0.5f, 0.9f);
        }
    }
'''
b = s.index(end_marker, a) + len(end_marker)
s = s[:a] + r'''    // v8.73: models rebuilt with rounded boxes and real details; y up, z towards the viewer, front at +depth/2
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
''' + s[b:]
save('src/psplay/console3d.hpp', s)
print('patch_v873_a_models: ok')
