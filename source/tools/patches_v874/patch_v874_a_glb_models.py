# v8.74 (a): the user's own 3D models (.glb) for PS1, PS2, NES, Mega Drive, Master System and Game Boy.
#  - tools/models/glb2p3m.py converts a .glb (scene transforms, base-colour textures of metal-roughness and
#    specular-glossiness materials, their texCoord set) to .p3m + JPEG textures (1024 px, shared per image);
#    tools/models/convert_all.sh holds the turns found with textured previews (PS1 270, NES 180, Game Boy straightened with
#    PCA + 8 degrees). 166 MB of GLB -> 5.7 MB in assets/models.
#  - console3d: a Mesh is now a list of parts (VAO, indices, texture, material colour); the shader samples the texture when
#    use_tex is set. A console with a .p3m uses it; Game Gear and Atari 7800 keep the built models. Textures are decoded by
#    the cover decoder handed over by the app, with mipmaps; the texture binding is reset after drawing.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/psplay/console3d.hpp')
s = rep(s, '#include <cmath>', '#include <cmath>\n#include <cstdint>\n#include <cstring>\n#include <fcntl.h>\n#include <sys/stat.h>\n#include <unistd.h>')
s = rep(s, '''    struct Mesh
    {
        GLuint vao = 0, vbo = 0;
        GLsizei count = 0;
        float fit = 1.0f;
    };''', '''    struct Part // v8.74: one material of a model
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
    std::map<std::string, GLuint> textures_;''')
s = rep(s, '''class Row
{
  public:''', '''class Row
{
  public:
    void set_decoder(bool (*d)(const std::string &, std::vector<std::uint8_t> &, int &, int &)) { decode_ = d; } // v8.74''')
s = rep(s, '''                glBindVertexArray(m.vao);
                glDrawArrays(GL_TRIANGLES, 0, m.count);''', '''                for (const Part &p : m.parts) // v8.74: parts with their texture
                {
                    glUniform1i(glGetUniformLocation(prog_, "use_tex"), p.tex ? 1 : 0);
                    if (p.tex) { glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p.tex); }
                    glBindVertexArray(p.vao);
                    if (p.indexed) { glVertexAttrib3f(2, p.fac[0], p.fac[1], p.fac[2]); glDrawElements(GL_TRIANGLES, p.count, GL_UNSIGNED_INT, nullptr); }
                    else glDrawArrays(GL_TRIANGLES, 0, p.count);
                }
                glBindTexture(GL_TEXTURE_2D, 0);''')
s = rep(s, '''layout(location=0) in vec3 a_pos; layout(location=1) in vec3 a_nrm; layout(location=2) in vec3 a_col;
uniform mat4 vp, model; out vec3 p_w; out vec3 n_w; out vec3 col;
void main(){ vec4 w = model * vec4(a_pos, 1.0); p_w = w.xyz; n_w = mat3(model) * a_nrm; col = a_col; gl_Position = vp * w; }''', '''layout(location=0) in vec3 a_pos; layout(location=1) in vec3 a_nrm; layout(location=2) in vec3 a_col; layout(location=3) in vec2 a_uv;
uniform mat4 vp, model; out vec3 p_w; out vec3 n_w; out vec3 col; out vec2 uv;
void main(){ vec4 w = model * vec4(a_pos, 1.0); p_w = w.xyz; n_w = mat3(model) * a_nrm; col = a_col; uv = a_uv; gl_Position = vp * w; }''')
s = rep(s, '''in vec3 p_w; in vec3 n_w; in vec3 col; out vec4 o;
uniform vec3 eye, light; uniform int refl; uniform float dim;
void main(){
  vec3 N = normalize(n_w), L = normalize(light), V = normalize(eye - p_w), H = normalize(L + V);
  if (refl == 1) N.y = -N.y;
  float diff = max(dot(N, L), 0.0);
  vec3 c = col * (0.32 + 0.78 * diff) + 0.22 * pow(max(dot(N, H), 0.0), 40.0);''', '''in vec3 p_w; in vec3 n_w; in vec3 col; in vec2 uv; out vec4 o;
uniform vec3 eye, light; uniform int refl; uniform float dim; uniform int use_tex; uniform sampler2D tex;
void main(){
  vec3 N = normalize(n_w), L = normalize(light), V = normalize(eye - p_w), H = normalize(L + V);
  if (refl == 1) N.y = -N.y;
  float diff = max(dot(N, L), 0.0);
  vec3 base = use_tex == 1 ? col * texture(tex, uv).rgb : col;   // v8.74: textured models
  vec3 c = base * (0.32 + 0.78 * diff) + 0.22 * pow(max(dot(N, H), 0.0), 40.0);''')
s = rep(s, '''    const Mesh &mesh(const std::string &k)
    {
        auto it = meshes_.find(k);
        if (it != meshes_.end())
            return it->second;
        Builder b;
        Mesh m;
        model_of(k, b, m.fit);
        glGenVertexArrays(1, &m.vao);
        glBindVertexArray(m.vao);
        glGenBuffers(1, &m.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, m.vbo);''', '''    // v8.74: the user's models (assets/models/<key>.p3m, made by tools/models/glb2p3m.py)
    static bool read_all(const std::string &path, std::vector<std::uint8_t> &out)
    {
        const int fd = ::open(path.c_str(), O_RDONLY);
        if (fd < 0) return false;
        struct stat st {};
        if (::fstat(fd, &st) != 0 || st.st_size <= 0) { ::close(fd); return false; }
        out.resize(static_cast<std::size_t>(st.st_size));
        std::size_t got = 0;
        while (got < out.size()) { const ssize_t r = ::read(fd, out.data() + got, out.size() - got); if (r <= 0) break; got += static_cast<std::size_t>(r); }
        ::close(fd);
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
            static const char *kBuilt[] = {"psx", "nes", "gb", "md", "sms", "gg", "a7800"};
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
        glBindBuffer(GL_ARRAY_BUFFER, part.vbo);''')
s = rep(s, '''        glBindBuffer(GL_ARRAY_BUFFER, 0);
        m.count = static_cast<GLsizei>(b.v.size() / 9);
        return meshes_[k] = m;''', '''        glDisableVertexAttribArray(3);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        part.count = static_cast<GLsizei>(b.v.size() / 9);
        m.parts.push_back(part);
        return meshes_[k] = m;''')
save('src/psplay/console3d.hpp', s)
c = load('src/concepts/psplay.cpp')
c = rep(c, '''        const GLuint tex = console_row_.render(models, emu_row_focus_,''', '''        console_row_.set_decoder([](const std::string &p, std::vector<std::uint8_t> &px, int &w, int &h) { // v8.74: model textures
            return psplay::image_decode(p, px, w, h, 1024);
        });
        const GLuint tex = console_row_.render(models, emu_row_focus_,''')
save('src/concepts/psplay.cpp', c)
print('patch_v874_a_glb_models: ok')
