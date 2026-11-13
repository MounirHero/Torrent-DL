// ppweb_webgl.cpp (b51) - WebGL 1 for <canvas> on the console's OpenGL (Mesa): an EGL context of its own on the engine
// thread, drawing into an offscreen framebuffer; after a frame the pixels become the canvas picture
// ("ppweb-canvas:<id>", like the 2D canvas). OpenGL ES 2/3 when the driver has it (shaders as they are); else desktop
// core (the PS5 app's API): a default vertex array, GLSL ES 1.00 shaders translated to GLSL 3.30, LUMINANCE / ALPHA
// textures as swizzled RED / RG. JS calls __N.gl(ctx, op, ...) with the op numbers of ppweb_webgl_ops.inc.
#include "psplay/quickjs_ng.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#ifdef PPWEB_HOST_TEST
#include <GLES3/gl3.h>
#else
#define GL_GLEXT_PROTOTYPES 1
#include <GL/glcorearb.h>
#endif
#include <string>
#include <vector>
#include <map>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#ifndef GL_LUMINANCE
#define GL_LUMINANCE 0x1909
#define GL_ALPHA 0x1906
#define GL_LUMINANCE_ALPHA 0x190A
#endif
#ifndef GL_PROGRAM_POINT_SIZE
#define GL_PROGRAM_POINT_SIZE 0x8642
#endif
#ifndef GL_MAX_VARYING_VECTORS
#define GL_MAX_VARYING_VECTORS 0x8DFC
#endif
#ifndef GL_MAX_VERTEX_UNIFORM_VECTORS
#define GL_MAX_VERTEX_UNIFORM_VECTORS 0x8DFB
#define GL_MAX_FRAGMENT_UNIFORM_VECTORS 0x8DFD
#endif
#include "ppweb_webgl_ops.inc"

extern "C" void ppweb_canvas_publish(int id, const unsigned char *rgba, int w, int h);
extern "C" int ppweb_image_rgba(const char *url, const unsigned char **rgba, int *w, int *h);

namespace {
EGLDisplay g_dpy = EGL_NO_DISPLAY;
bool g_tried = false, g_es = true;
EGLConfig g_cfg = nullptr;
struct GLC { EGLContext ctx = EGL_NO_CONTEXT; EGLSurface surf = EGL_NO_SURFACE; GLuint fbo = 0, color = 0, depth = 0, vao = 0; int w = 0, h = 0, canvas = 0;
             bool dirty = false, flip = false, premul = false; std::vector<unsigned char> px; std::map<GLuint, int> shader_type; };
std::map<int, GLC *> g_ctxs;
std::map<int, GLsync> g_syncs; int g_sync_seq = 0;   // WebGL 2 fence syncs (b52)
int g_seq = 0;
GLC *g_cur = nullptr;

bool display_init() {
    if (g_tried) return g_dpy != EGL_NO_DISPLAY;
    g_tried = true;
#ifdef PPWEB_HOST_TEST
    auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    g_dpy = gpd ? gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr) : eglGetDisplay(EGL_DEFAULT_DISPLAY);
#else
    g_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
#endif
    EGLint ma = 0, mi = 0;
    if (g_dpy == EGL_NO_DISPLAY || !eglInitialize(g_dpy, &ma, &mi)) { g_dpy = EGL_NO_DISPLAY; return false; }
    return true;
}
bool make_current(GLC *c) {
    if (!c) return false;
    if (g_cur == c && eglGetCurrentContext() == c->ctx) return true;
    if (!eglMakeCurrent(g_dpy, c->surf, c->surf, c->ctx)) return false;
    g_cur = c;
    glBindFramebuffer(GL_FRAMEBUFFER, c->fbo);
    return true;
}
void size_fbo(GLC *c, int w, int h) {
    c->w = std::max(1, std::min(w, 4096)); c->h = std::max(1, std::min(h, 4096));
    if (!c->fbo) { glGenFramebuffers(1, &c->fbo); glGenRenderbuffers(1, &c->color); glGenRenderbuffers(1, &c->depth); }
    glBindRenderbuffer(GL_RENDERBUFFER, c->color); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, c->w, c->h);
    glBindRenderbuffer(GL_RENDERBUFFER, c->depth); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, c->w, c->h);
    glBindFramebuffer(GL_FRAMEBUFFER, c->fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, c->color);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, c->depth);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, c->depth);
    glViewport(0, 0, c->w, c->h);
    glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    c->dirty = true;
}
GLC *create(int w, int h, int canvas) {
    if (!display_init()) return nullptr;
    GLC *c = new GLC(); c->canvas = canvas;
    for (int attempt = 0; attempt < 2 && c->ctx == EGL_NO_CONTEXT; attempt++) {
        const bool es = attempt == 0;   // OpenGL ES first, desktop core next
        if (!eglBindAPI(es ? EGL_OPENGL_ES_API : EGL_OPENGL_API)) continue;
        const EGLint ca[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, es ? EGL_OPENGL_ES2_BIT : EGL_OPENGL_BIT,
                             EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
        EGLint n = 0;
        if (!eglChooseConfig(g_dpy, ca, &g_cfg, 1, &n) || n < 1) continue;
        const EGLint es_attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
        const EGLint es2_attr[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
        const EGLint gl_attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
        // b52: WebGL 2 uses texStorage / internal-format queries / clearBuffer: core from 4.2 - ask for the newest first
        const EGLint gl46[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
        const EGLint gl45[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
        if (!es) { c->ctx = eglCreateContext(g_dpy, g_cfg, EGL_NO_CONTEXT, gl46); if (c->ctx == EGL_NO_CONTEXT) c->ctx = eglCreateContext(g_dpy, g_cfg, EGL_NO_CONTEXT, gl45); }
        if (c->ctx == EGL_NO_CONTEXT) c->ctx = eglCreateContext(g_dpy, g_cfg, EGL_NO_CONTEXT, es ? es_attr : gl_attr);
        if (c->ctx == EGL_NO_CONTEXT && es) c->ctx = eglCreateContext(g_dpy, g_cfg, EGL_NO_CONTEXT, es2_attr);
        if (c->ctx != EGL_NO_CONTEXT) {
            g_es = es;
            const EGLint pa[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
            c->surf = eglCreatePbufferSurface(g_dpy, g_cfg, pa);
        }
    }
    if (c->ctx == EGL_NO_CONTEXT) { delete c; return nullptr; }
    g_cur = nullptr;
    if (!make_current(c)) { eglDestroyContext(g_dpy, c->ctx); delete c; return nullptr; }
    if (!g_es) { glGenVertexArrays(1, &c->vao); glBindVertexArray(c->vao); glEnable(GL_PROGRAM_POINT_SIZE); }   // core: a VAO must be bound, point size from the shader
    size_fbo(c, w, h);
    return c;
}
// GLSL ES 1.00 -> GLSL 3.30 core (desktop contexts only)
std::string translate(const std::string &src, bool vertex) {
    std::string s = src, out;
    {   // WebGL 2 (b52): GLSL ES 3.00 is GLSL 3.30 apart from the version line and the ES extension directives
        std::size_t a = s.find_first_not_of(" \t\r\n");
        if (a != std::string::npos && s.compare(a, 15, "#version 300 es") == 0) {
            std::string body; std::size_t i = 0; bool first = true;
            while (i < s.size()) {
                std::size_t e = s.find('\n', i); if (e == std::string::npos) e = s.size();
                std::string ln = s.substr(i, e - i), t = ln; while (!t.empty() && std::isspace((unsigned char)t[0])) t.erase(0, 1);
                if (first && t.rfind("#version", 0) == 0) { ln = "#version 330 core\n#define GL_ES 1"; first = false; }
                else if (t.rfind("#extension", 0) == 0) ln = "";
                body += ln + "\n"; i = e + 1;
            }
            return body;
        }
    }
    auto word = [&](std::string &t, const std::string &a, const std::string &b) {
        std::size_t p = 0;
        while ((p = t.find(a, p)) != std::string::npos) {
            const bool l = p == 0 || !(std::isalnum((unsigned char)t[p - 1]) || t[p - 1] == '_');
            const bool r = p + a.size() >= t.size() || !(std::isalnum((unsigned char)t[p + a.size()]) || t[p + a.size()] == '_');
            if (l && r) { t.replace(p, a.size(), b); p += b.size(); } else p += a.size();
        }
    };
    // drop #version / precision lines' version only; keep #extension lines out (core has them built in)
    std::string body; std::size_t i = 0;
    while (i < s.size()) {
        std::size_t e = s.find('\n', i); if (e == std::string::npos) e = s.size();
        std::string ln = s.substr(i, e - i);
        std::string t = ln; while (!t.empty() && std::isspace((unsigned char)t[0])) t.erase(0, 1);
        if (t.rfind("#version", 0) == 0 || t.rfind("#extension", 0) == 0) ln = "";
        body += ln + "\n"; i = e + 1;
    }
    if (vertex) { word(body, "attribute", "in"); word(body, "varying", "out"); }
    else { word(body, "varying", "in"); word(body, "gl_FragColor", "pp_FragColor"); word(body, "gl_FragData[0]", "pp_FragColor"); }
    word(body, "texture2D", "texture"); word(body, "textureCube", "texture"); word(body, "texture2DLod", "textureLod"); word(body, "textureCubeLod", "textureLod");
    word(body, "texture2DProj", "textureProj");
    out = "#version 330 core\n";
    if (!vertex) out += "out vec4 pp_FragColor;\n";
    out += "#define GL_ES 1\n" + body;
    return out;
}
uint8_t *data_of(JSContext *c, JSValueConst v, size_t *len) {
    *len = 0;
    if (JS_IsNull(v) || JS_IsUndefined(v)) return nullptr;
    size_t n = 0;
    uint8_t *p = JS_GetArrayBuffer(c, &n, v);
    if (p) { *len = n; return p; }
    JS_FreeValue(c, JS_GetException(c));
    size_t off = 0, bl = 0, bpe = 0;
    JSValue ab = JS_GetTypedArrayBuffer(c, v, &off, &bl, &bpe);
    if (JS_IsException(ab)) { JS_FreeValue(c, JS_GetException(c)); return nullptr; }
    p = JS_GetArrayBuffer(c, &n, ab);
    JS_FreeValue(c, ab);
    if (!p || off + bl > n) return nullptr;
    *len = bl;
    return p + off;
}
void upload_rgba(GLC *gc, GLenum target, GLint level, const unsigned char *px, int w, int h, bool sub, int xo, int yo, GLenum ifmt = 0) {
    std::vector<unsigned char> tmp;
    const unsigned char *src = px;
    if (gc->flip || gc->premul) {
        tmp.assign(px, px + (size_t)w * h * 4);
        if (gc->premul) for (size_t i = 0; i < tmp.size(); i += 4) { const unsigned a = tmp[i + 3]; tmp[i] = (unsigned char)(tmp[i] * a / 255); tmp[i + 1] = (unsigned char)(tmp[i + 1] * a / 255); tmp[i + 2] = (unsigned char)(tmp[i + 2] * a / 255); }
        if (gc->flip) for (int y = 0; y < h / 2; y++) std::swap_ranges(tmp.begin() + (size_t)y * w * 4, tmp.begin() + (size_t)(y + 1) * w * 4, tmp.begin() + (size_t)(h - 1 - y) * w * 4);
        src = tmp.data();
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (sub) glTexSubImage2D(target, level, xo, yo, w, h, GL_RGBA, GL_UNSIGNED_BYTE, src);
    else glTexImage2D(target, level, ifmt ? (GLint)ifmt : (GLint)GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
}
}

extern "C" JSValue ppweb_webgl_native(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    auto U = [&](int i) -> uint32_t { uint32_t v = 0; if (i < argc) { double d = 0; JS_ToFloat64(c, &d, argv[i]); v = (uint32_t)(int64_t)d; } return v; };
    auto I = [&](int i) -> int32_t { int32_t v = 0; if (i < argc) JS_ToInt32(c, &v, argv[i]); return v; };
    auto F = [&](int i) -> float { double v = 0; if (i < argc) JS_ToFloat64(c, &v, argv[i]); return (float)v; };
    auto B = [&](int i) -> bool { return i < argc && JS_ToBool(c, argv[i]) == 1; };
    auto S = [&](int i) { std::string r; if (i < argc) { const char *x = JS_ToCString(c, argv[i]); if (x) { r = x; JS_FreeCString(c, x); } } return r; };
    const int ctxid = I(0), op = I(1);
    struct ErrCheck {   // PPGL_DEBUG: report the operation that raised a GL error (host tests)
        int op; bool on; ErrCheck(int o) : op(o), on(getenv("PPGL_DEBUG") != nullptr) {}
        ~ErrCheck() { if (!on) return; GLenum e = glGetError(); if (e) fprintf(stderr, "[ppgl] op %d -> GL error 0x%x\n", op, e); }
    } errcheck(op);
    if (op == OP_create) {   // w, h, canvas id -> context id (0: no WebGL here)
        GLC *g = create(I(2), I(3), I(4));
        if (!g) return JS_NewInt32(c, 0);
        const int id = ++g_seq; g_ctxs[id] = g;
        return JS_NewInt32(c, id);
    }
    auto it = g_ctxs.find(ctxid);
    if (it == g_ctxs.end()) return JS_UNDEFINED;
    GLC *gc = it->second;
    if (!make_current(gc)) return JS_UNDEFINED;
    // WebGL's own pixel-store parameters (flip, premultiply, color conversion) are kept here, never given to GL
    if (op == OP_pixelStorei_gl && (U(2) == 0x9240 || U(2) == 0x9241 || U(2) == 0x9243)) { if (U(2) == 0x9240) gc->flip = I(3) != 0; else if (U(2) == 0x9241) gc->premul = I(3) != 0; return JS_UNDEFINED; }
    switch (op) {
    PPGL_SIMPLE_CASES
    case OP_createBuffer: { GLuint o = 0; glGenBuffers(1, &o); return JS_NewUint32(c, o); }
    case OP_createTexture: { GLuint o = 0; glGenTextures(1, &o); return JS_NewUint32(c, o); }
    case OP_createFramebuffer: { GLuint o = 0; glGenFramebuffers(1, &o); return JS_NewUint32(c, o); }
    case OP_createRenderbuffer: { GLuint o = 0; glGenRenderbuffers(1, &o); return JS_NewUint32(c, o); }
    case OP_createVertexArray: { GLuint o = 0; glGenVertexArrays(1, &o); return JS_NewUint32(c, o); }
    case OP_createProgram: return JS_NewUint32(c, glCreateProgram());
    case OP_createShader: { const GLuint o = glCreateShader(U(2)); gc->shader_type[o] = (int)U(2); return JS_NewUint32(c, o); }
    case OP_deleteBuffer: { GLuint o = U(2); glDeleteBuffers(1, &o); break; }
    case OP_deleteTexture: { GLuint o = U(2); glDeleteTextures(1, &o); break; }
    case OP_deleteFramebuffer: { GLuint o = U(2); glDeleteFramebuffers(1, &o); break; }
    case OP_deleteRenderbuffer: { GLuint o = U(2); glDeleteRenderbuffers(1, &o); break; }
    case OP_deleteVertexArray: { GLuint o = U(2); glDeleteVertexArrays(1, &o); break; }
    case OP_deleteProgram: glDeleteProgram(U(2)); break;
    case OP_deleteShader: glDeleteShader(U(2)); gc->shader_type.erase(U(2)); break;
    case OP_bindFramebuffer: glBindFramebuffer(U(2), U(3) ? U(3) : gc->fbo); break;   // null = the canvas's own framebuffer
    case OP_bindRenderbuffer: glBindRenderbuffer(U(2), U(3)); break;
    case OP_bufferData: {   // target, data | size, usage
        size_t n = 0; uint8_t *p = data_of(c, argv[3], &n);
        if (p) glBufferData(U(2), (GLsizeiptr)n, p, U(5)); else glBufferData(U(2), (GLsizeiptr)U(4), nullptr, U(5));   // JS: target, data | null, size, usage
        break;
    }
    case OP_bufferSubData: { size_t n = 0; uint8_t *p = data_of(c, argv[4], &n); if (p) glBufferSubData(U(2), (GLintptr)U(3), (GLsizeiptr)n, p); break; }
    case OP_shaderSource: {
        std::string src = S(3);
        if (!g_es) { auto t = gc->shader_type.find(U(2)); src = translate(src, t == gc->shader_type.end() || t->second == (int)GL_VERTEX_SHADER); }
        const char *p = src.c_str(); glShaderSource(U(2), 1, &p, nullptr);
        break;
    }
    case OP_getShaderSource: { GLint n = 0; glGetShaderiv(U(2), GL_SHADER_SOURCE_LENGTH, &n); std::string b((size_t)std::max(1, n), '\0'); glGetShaderSource(U(2), n, nullptr, &b[0]); return JS_NewString(c, b.c_str()); }
    case OP_getShaderParameter: { GLint v = 0; glGetShaderiv(U(2), U(3), &v); return (U(3) == GL_SHADER_TYPE) ? JS_NewInt32(c, v) : (U(3) == GL_COMPILE_STATUS || U(3) == GL_DELETE_STATUS) ? JS_NewBool(c, v) : JS_NewInt32(c, v); }
    case OP_getProgramParameter: { GLint v = 0; glGetProgramiv(U(2), U(3), &v); const GLenum p = U(3); return (p == GL_LINK_STATUS || p == GL_DELETE_STATUS || p == GL_VALIDATE_STATUS) ? JS_NewBool(c, v) : JS_NewInt32(c, v); }
    case OP_getShaderInfoLog: { GLint n = 0; glGetShaderiv(U(2), GL_INFO_LOG_LENGTH, &n); std::string b((size_t)std::max(1, n), '\0'); glGetShaderInfoLog(U(2), n, nullptr, &b[0]); return JS_NewString(c, b.c_str()); }
    case OP_getProgramInfoLog: { GLint n = 0; glGetProgramiv(U(2), GL_INFO_LOG_LENGTH, &n); std::string b((size_t)std::max(1, n), '\0'); glGetProgramInfoLog(U(2), n, nullptr, &b[0]); return JS_NewString(c, b.c_str()); }
    case OP_getUniformLocation: { const GLint l = glGetUniformLocation(U(2), S(3).c_str()); return l < 0 ? JS_NULL : JS_NewInt32(c, l); }
    case OP_getAttribLocation: return JS_NewInt32(c, glGetAttribLocation(U(2), S(3).c_str()));
    case OP_bindAttribLocation: glBindAttribLocation(U(2), U(3), S(4).c_str()); break;
    case OP_getActiveAttrib: case OP_getActiveUniform: {
        char name[256] = ""; GLint size = 0; GLenum type = 0; GLsizei len = 0;
        if (op == OP_getActiveAttrib) glGetActiveAttrib(U(2), U(3), sizeof name, &len, &size, &type, name); else glGetActiveUniform(U(2), U(3), sizeof name, &len, &size, &type, name);
        if (!len) return JS_NULL;
        JSValue o = JS_NewObject(c); JS_SetPropertyStr(c, o, "name", JS_NewString(c, name)); JS_SetPropertyStr(c, o, "size", JS_NewInt32(c, size)); JS_SetPropertyStr(c, o, "type", JS_NewUint32(c, type));
        return o;
    }
    case OP_uniformv: {   // kind (0 f, 1 i), components, location, data
        size_t n = 0; uint8_t *p = data_of(c, argv[5], &n); if (!p) break;
        const int k = I(2), comp = I(3); const GLint loc = I(4);
        const GLsizei count = (GLsizei)(n / 4 / (size_t)std::max(1, comp));
        if (k == 0) { const GLfloat *f = (const GLfloat *)p; if (comp == 1) glUniform1fv(loc, count, f); else if (comp == 2) glUniform2fv(loc, count, f); else if (comp == 3) glUniform3fv(loc, count, f); else glUniform4fv(loc, count, f); }
        else { const GLint *v = (const GLint *)p; if (comp == 1) glUniform1iv(loc, count, v); else if (comp == 2) glUniform2iv(loc, count, v); else if (comp == 3) glUniform3iv(loc, count, v); else glUniform4iv(loc, count, v); }
        break;
    }
    case OP_uniformMatrixv: {   // n (2/3/4), location, transpose, data
        size_t nb = 0; uint8_t *p = data_of(c, argv[5], &nb); if (!p) break;
        const int d = I(2); const GLsizei count = (GLsizei)(nb / 4 / (size_t)(d * d));
        if (d == 2) glUniformMatrix2fv(I(3), count, B(4), (const GLfloat *)p); else if (d == 3) glUniformMatrix3fv(I(3), count, B(4), (const GLfloat *)p); else glUniformMatrix4fv(I(3), count, B(4), (const GLfloat *)p);
        break;
    }
    case OP_vertexAttribv: { size_t n = 0; uint8_t *p = data_of(c, argv[4], &n); if (!p) break; const int k = I(3); const GLfloat *f = (const GLfloat *)p;
        if (k == 1) glVertexAttrib1fv(U(2), f); else if (k == 2) glVertexAttrib2fv(U(2), f); else if (k == 3) glVertexAttrib3fv(U(2), f); else glVertexAttrib4fv(U(2), f); break; }
    case OP_vertexAttribPointer: glVertexAttribPointer(U(2), I(3), U(4), B(5), I(6), (const void *)(uintptr_t)U(7)); break;
    case OP_drawElements: glDrawElements(U(2), I(3), U(4), (const void *)(uintptr_t)U(5)); gc->dirty = true; break;
    case OP_drawElementsInstanced: glDrawElementsInstanced(U(2), I(3), U(4), (const void *)(uintptr_t)U(5), I(6)); gc->dirty = true; break;
    case OP_texImage2D: {   // target, level, internalformat, w, h, border, format, type, data
        size_t n = 0; uint8_t *p = argc > 10 ? data_of(c, argv[10], &n) : nullptr;
        GLenum ifmt = U(4), fmt = U(8);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        if (!g_es && (fmt == GL_LUMINANCE || fmt == GL_ALPHA || fmt == GL_LUMINANCE_ALPHA)) {   // core: RED / RG + swizzle
            const GLenum f2 = fmt == GL_LUMINANCE_ALPHA ? GL_RG : GL_RED;
            glTexImage2D(U(2), I(3), (GLint)(fmt == GL_LUMINANCE_ALPHA ? GL_RG8 : GL_R8), I(5), I(6), 0, f2, U(9), p);
            GLint sw[4] = {GL_RED, GL_RED, GL_RED, GL_ONE};
            if (fmt == GL_ALPHA) { sw[0] = sw[1] = sw[2] = GL_ZERO; sw[3] = GL_RED; } else if (fmt == GL_LUMINANCE_ALPHA) sw[3] = GL_GREEN;
            glTexParameteri(U(2), GL_TEXTURE_SWIZZLE_R, sw[0]); glTexParameteri(U(2), GL_TEXTURE_SWIZZLE_G, sw[1]); glTexParameteri(U(2), GL_TEXTURE_SWIZZLE_B, sw[2]); glTexParameteri(U(2), GL_TEXTURE_SWIZZLE_A, sw[3]);
        } else {
            if (p && (gc->flip || gc->premul) && fmt == GL_RGBA && U(9) == GL_UNSIGNED_BYTE) { upload_rgba(gc, U(2), I(3), p, I(5), I(6), false, 0, 0); break; }
            glTexImage2D(U(2), I(3), (GLint)ifmt, I(5), I(6), 0, fmt, U(9), p);
        }
        break;
    }
    case OP_texSubImage2D: { size_t n = 0; uint8_t *p = data_of(c, argv[10], &n); if (p) { glPixelStorei(GL_UNPACK_ALIGNMENT, 4); glTexSubImage2D(U(2), I(3), I(4), I(5), I(6), I(7), U(8), U(9), p); } break; }
    case OP_texImageSource: {   // target, level, url ("ppweb-canvas:N" or a picture), sub, x, y - an <img> / <canvas> / ImageData already as RGBA
        const unsigned char *px = nullptr; int w = 0, h = 0;
        const std::string src = S(4);
        size_t n = 0; uint8_t *raw = argc > 8 ? data_of(c, argv[8], &n) : nullptr;   // JS: target, level, url, sub, x, y, rgba, w, h
        if (raw) { px = raw; w = I(9); h = I(10); if ((size_t)w * h * 4 > n) return JS_FALSE; }
        else if (!ppweb_image_rgba(src.c_str(), &px, &w, &h)) return JS_FALSE;
        upload_rgba(gc, U(2), I(3), px, w, h, B(5), I(6), I(7), argc > 11 ? U(11) : 0);
        return JS_TRUE;
    }
    case OP_readPixels: {   // x, y, w, h, format, type, data
        size_t n = 0; uint8_t *p = data_of(c, argv[8], &n);
        if (p && n >= (size_t)I(4) * (size_t)I(5) * 4) { glPixelStorei(GL_PACK_ALIGNMENT, 4); glReadPixels(I(2), I(3), I(4), I(5), U(6), U(7), p); }
        break;
    }
    case OP_getError: return JS_NewUint32(c, glGetError());
    case OP_isEnabled: return JS_NewBool(c, glIsEnabled(U(2)));
    case OP_checkFramebufferStatus: return JS_NewUint32(c, glCheckFramebufferStatus(U(2)));
    case OP_getBufferParameter: { GLint v = 0; glGetBufferParameteriv(U(2), U(3), &v); return JS_NewInt32(c, v); }
    case OP_getTexParameter: { GLint v = 0; glGetTexParameteriv(U(2), U(3), &v); return JS_NewInt32(c, v); }
    case OP_getRenderbufferParameter: { GLint v = 0; glGetRenderbufferParameteriv(U(2), U(3), &v); return JS_NewInt32(c, v); }
    case OP_getFramebufferAttachmentParameter: { GLint v = 0; glGetFramebufferAttachmentParameteriv(U(2), U(3), U(4), &v); return JS_NewInt32(c, v); }
    case OP_getVertexAttrib: { GLint v = 0; glGetVertexAttribiv(U(2), U(3), &v); return JS_NewInt32(c, v); }
    case OP_getShaderPrecisionFormat: { JSValue o = JS_NewObject(c); JS_SetPropertyStr(c, o, "rangeMin", JS_NewInt32(c, 127)); JS_SetPropertyStr(c, o, "rangeMax", JS_NewInt32(c, 127)); JS_SetPropertyStr(c, o, "precision", JS_NewInt32(c, 23)); return o; }
    case OP_isObject: { const int k = I(2); const GLuint o = U(3); return JS_NewBool(c, k == 0 ? glIsBuffer(o) : k == 1 ? glIsTexture(o) : k == 2 ? glIsProgram(o) : k == 3 ? glIsShader(o) : k == 4 ? glIsFramebuffer(o) : glIsRenderbuffer(o)); }
    case OP_getParameter: {   // kind: 0 int, 1 int[], 2 float, 3 float[], 4 bool, 5 bool[], 6 string; count for arrays
        const GLenum p = U(2); const int kind = I(3), cnt = I(4);
        if (kind == 6) { const char *s = (const char *)glGetString(p); return JS_NewString(c, s ? s : ""); }
        if (kind == 0) {
            GLint v = 0;
            if (!g_es && (p == GL_MAX_VARYING_VECTORS || p == GL_MAX_VERTEX_UNIFORM_VECTORS || p == GL_MAX_FRAGMENT_UNIFORM_VECTORS)) {   // ES-only names: from the core components
                const GLenum q = p == GL_MAX_VARYING_VECTORS ? 0x8B4B /*MAX_VARYING_COMPONENTS*/ : p == GL_MAX_VERTEX_UNIFORM_VECTORS ? 0x8B4A /*MAX_VERTEX_UNIFORM_COMPONENTS*/ : 0x8B49;
                glGetIntegerv(q, &v); return JS_NewInt32(c, v / 4);
            }
            glGetIntegerv(p, &v);
            if ((p == GL_FRAMEBUFFER_BINDING) && (GLuint)v == gc->fbo) v = 0;   // the canvas's own framebuffer is "null"
            return JS_NewInt32(c, v);
        }
        if (kind == 2) { GLfloat v = 0; glGetFloatv(p, &v); return JS_NewFloat64(c, v); }
        if (kind == 4) { GLboolean v = 0; glGetBooleanv(p, &v); return JS_NewBool(c, v); }
        JSValue a = JS_NewArray(c);
        if (kind == 1) { GLint v[16] = {0}; glGetIntegerv(p, v); for (int k = 0; k < cnt && k < 16; k++) JS_SetPropertyUint32(c, a, (uint32_t)k, JS_NewInt32(c, v[k])); }
        else if (kind == 3) { GLfloat v[16] = {0}; glGetFloatv(p, v); for (int k = 0; k < cnt && k < 16; k++) JS_SetPropertyUint32(c, a, (uint32_t)k, JS_NewFloat64(c, v[k])); }
        else { GLboolean v[16] = {0}; glGetBooleanv(p, v); for (int k = 0; k < cnt && k < 16; k++) JS_SetPropertyUint32(c, a, (uint32_t)k, JS_NewBool(c, v[k])); }
        return a;
    }
    case OP_resize: size_fbo(gc, I(2), I(3)); break;
    case OP_compressedTexImage2D: break;   // no compressed formats offered (getExtension says so)
    case OP_free: {
        glDeleteFramebuffers(1, &gc->fbo); glDeleteRenderbuffers(1, &gc->color); glDeleteRenderbuffers(1, &gc->depth);
        eglMakeCurrent(g_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); g_cur = nullptr;
        eglDestroySurface(g_dpy, gc->surf); eglDestroyContext(g_dpy, gc->ctx); delete gc; g_ctxs.erase(it);
        return JS_UNDEFINED;
    }

    // ---------------------------------------------------------------- WebGL 2 (b52)
    case OP_createSampler: { GLuint o = 0; glGenSamplers(1, &o); return JS_NewUint32(c, o); }
    case OP_deleteSampler: { GLuint o = U(2); glDeleteSamplers(1, &o); break; }
    case OP_createQuery: { GLuint o = 0; glGenQueries(1, &o); return JS_NewUint32(c, o); }
    case OP_deleteQuery: { GLuint o = U(2); glDeleteQueries(1, &o); break; }
    case OP_createTransformFeedback: { GLuint o = 0; glGenTransformFeedbacks(1, &o); return JS_NewUint32(c, o); }
    case OP_deleteTransformFeedback: { GLuint o = U(2); glDeleteTransformFeedbacks(1, &o); break; }
    case OP_getUniformBlockIndex: { const std::string n = S(3); return JS_NewUint32(c, glGetUniformBlockIndex(U(2), n.c_str())); }
    case OP_getActiveUniformBlockParameter: {   // program, block, pname
        const GLuint prog = U(2), blk = U(3); const GLenum pn = U(4);
        if (pn == 0x8A43) {   // UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES: an Uint32Array
            GLint n = 0; glGetActiveUniformBlockiv(prog, blk, 0x8A42, &n);
            std::vector<GLint> v((size_t)std::max(0, n)); if (n > 0) glGetActiveUniformBlockiv(prog, blk, pn, v.data());
            JSValue a = JS_NewArray(c); for (GLint k = 0; k < n; ++k) JS_SetPropertyUint32(c, a, (uint32_t)k, JS_NewUint32(c, (uint32_t)v[(size_t)k])); return a;
        }
        GLint v = 0; glGetActiveUniformBlockiv(prog, blk, pn, &v);
        if (pn == 0x8A44 || pn == 0x8A46) return JS_NewBool(c, v != 0);
        return JS_NewInt32(c, v);
    }
    case OP_getActiveUniformBlockName: { char b[256] = {0}; GLsizei n = 0; glGetActiveUniformBlockName(U(2), U(3), sizeof b, &n, b); return JS_NewStringLen(c, b, (size_t)n); }
    case OP_getUniformIndices: {   // program, [names]
        std::vector<std::string> names; std::vector<const char *> ptrs;
        int64_t len = 0; JS_GetLength(c, argv[3], &len);
        for (int64_t k = 0; k < len; ++k) { JSValue e = JS_GetPropertyUint32(c, argv[3], (uint32_t)k); const char *x = JS_ToCString(c, e); names.push_back(x ? x : ""); if (x) JS_FreeCString(c, x); JS_FreeValue(c, e); }
        for (auto &n : names) ptrs.push_back(n.c_str());
        std::vector<GLuint> out(names.size()); if (!names.empty()) glGetUniformIndices(U(2), (GLsizei)names.size(), ptrs.data(), out.data());
        JSValue a = JS_NewArray(c); for (size_t k = 0; k < out.size(); ++k) JS_SetPropertyUint32(c, a, (uint32_t)k, JS_NewUint32(c, out[k])); return a;
    }
    case OP_getActiveUniforms: {   // program, [indices], pname
        std::vector<GLuint> idx; int64_t len = 0; JS_GetLength(c, argv[3], &len);
        for (int64_t k = 0; k < len; ++k) { JSValue e = JS_GetPropertyUint32(c, argv[3], (uint32_t)k); uint32_t v = 0; JS_ToUint32(c, &v, e); JS_FreeValue(c, e); idx.push_back(v); }
        std::vector<GLint> out(idx.size()); if (!idx.empty()) glGetActiveUniformsiv(U(2), (GLsizei)idx.size(), idx.data(), U(4), out.data());
        JSValue a = JS_NewArray(c);
        for (size_t k = 0; k < out.size(); ++k) JS_SetPropertyUint32(c, a, (uint32_t)k, U(4) == 0x8A3E ? JS_NewBool(c, out[k] != 0) : (U(4) == 0x8A37 ? JS_NewUint32(c, (uint32_t)out[k]) : JS_NewInt32(c, out[k])));
        return a;
    }
    case OP_drawBuffers: {   // [buffers]; BACK on the canvas's own framebuffer is its color attachment
        std::vector<GLenum> b; int64_t len = 0; JS_GetLength(c, argv[2], &len);
        GLint cur = 0; glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &cur);
        for (int64_t k = 0; k < len; ++k) { JSValue e = JS_GetPropertyUint32(c, argv[2], (uint32_t)k); uint32_t v = 0; JS_ToUint32(c, &v, e); JS_FreeValue(c, e); if (v == 0x0405 && (GLuint)cur == gc->fbo) v = GL_COLOR_ATTACHMENT0; b.push_back(v); }
        if (!b.empty()) glDrawBuffers((GLsizei)b.size(), b.data());
        break;
    }
    case OP_readBuffer: { GLint cur = 0; glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &cur); GLenum v = U(2); if (v == 0x0405 && (GLuint)cur == gc->fbo) v = GL_COLOR_ATTACHMENT0; glReadBuffer(v); break; }
    case OP_clearBufferv: {   // kind (0 f, 1 i, 2 ui), buffer, drawbuffer, data
        size_t n = 0; uint8_t *p = data_of(c, argv[5], &n); if (!p) break;
        if (I(2) == 0) glClearBufferfv(U(3), I(4), (const GLfloat *)p); else if (I(2) == 1) glClearBufferiv(U(3), I(4), (const GLint *)p); else glClearBufferuiv(U(3), I(4), (const GLuint *)p);
        gc->dirty = true; break;
    }
    case OP_texImage3D: {   // target, level, ifmt, w, h, d, border, fmt, type, data | null
        size_t n = 0; uint8_t *p = data_of(c, argv[11], &n);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage3D(U(2), I(3), I(4), I(5), I(6), I(7), I(8), U(9), U(10), p);
        break;
    }
    case OP_texSubImage3D: {   // target, level, x, y, z, w, h, d, fmt, type, data
        size_t n = 0; uint8_t *p = data_of(c, argv[12], &n); if (!p) break;
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage3D(U(2), I(3), I(4), I(5), I(6), I(7), I(8), I(9), U(10), U(11), p);
        break;
    }
    case OP_getBufferSubData: {   // target, srcByteOffset, dst view
        size_t n = 0; uint8_t *p = data_of(c, argv[4], &n); if (!p || !n) break;
        void *m = glMapBufferRange(U(2), I(3), (GLsizeiptr)n, GL_MAP_READ_BIT);
        if (m) { memcpy(p, m, n); glUnmapBuffer(U(2)); }
        break;
    }
    case OP_vertexAttribIPointer: glVertexAttribIPointer(U(2), I(3), U(4), I(5), (const void *)(intptr_t)I(6)); break;
    case OP_drawRangeElements: glDrawRangeElements(U(2), U(3), U(4), I(5), U(6), (const void *)(intptr_t)I(7)); gc->dirty = true; break;
    case OP_getFragDataLocation: { const std::string n = S(3); return JS_NewInt32(c, glGetFragDataLocation(U(2), n.c_str())); }
    case OP_getIndexedParameter: { GLint v = 0; glGetIntegeri_v(U(2), U(3), &v); return JS_NewInt32(c, v); }
    case OP_getQueryParameter: { GLuint v = 0; glGetQueryObjectuiv(U(2), U(3), &v); if (U(3) == 0x8867) return JS_NewBool(c, v != 0); return JS_NewUint32(c, v); }
    case OP_getSamplerParameter: { if (U(3) == 0x813A || U(3) == 0x813B) { GLfloat f = 0; glGetSamplerParameterfv(U(2), U(3), &f); return JS_NewFloat64(c, f); } GLint v = 0; glGetSamplerParameteriv(U(2), U(3), &v); return JS_NewInt32(c, v); }
    case OP_getInternalformatParameter: {   // target, ifmt, pname (SAMPLES): an Int32Array-like array
        GLint n = 0; glGetInternalformativ(U(2), U(3), 0x9380, 1, &n);
        std::vector<GLint> v((size_t)std::max(0, n)); if (n > 0) glGetInternalformativ(U(2), U(3), U(4), n, v.data());
        JSValue a = JS_NewArray(c); for (GLint k = 0; k < n; ++k) JS_SetPropertyUint32(c, a, (uint32_t)k, JS_NewInt32(c, v[(size_t)k])); return a;
    }
    case OP_transformFeedbackVaryings: {   // program, [names], mode
        std::vector<std::string> names; std::vector<const char *> ptrs; int64_t len = 0; JS_GetLength(c, argv[3], &len);
        for (int64_t k = 0; k < len; ++k) { JSValue e = JS_GetPropertyUint32(c, argv[3], (uint32_t)k); const char *x = JS_ToCString(c, e); names.push_back(x ? x : ""); if (x) JS_FreeCString(c, x); JS_FreeValue(c, e); }
        for (auto &n : names) ptrs.push_back(n.c_str());
        glTransformFeedbackVaryings(U(2), (GLsizei)ptrs.size(), ptrs.data(), U(4));
        break;
    }
    case OP_getTransformFeedbackVarying: {
        char b[256] = {0}; GLsizei n = 0; GLsizei size = 0; GLenum type = 0;
        glGetTransformFeedbackVarying(U(2), U(3), sizeof b, &n, &size, &type, b);
        if (!n) return JS_NULL;
        JSValue o = JS_NewObject(c); JS_SetPropertyStr(c, o, "name", JS_NewStringLen(c, b, (size_t)n)); JS_SetPropertyStr(c, o, "size", JS_NewInt32(c, size)); JS_SetPropertyStr(c, o, "type", JS_NewUint32(c, type)); return o;
    }
    case OP_uniformMatrixNMv: {   // cols, rows, location, transpose, Float32Array
        size_t n = 0; uint8_t *p = data_of(c, argv[6], &n); if (!p) break;
        const int cols = I(2), rows = I(3), cnt = (int)(n / 4 / (size_t)(cols * rows)); const GLint loc = I(4); const GLboolean tr = B(5) ? 1 : 0; const GLfloat *f = (const GLfloat *)p;
        if (cols == 2 && rows == 3) glUniformMatrix2x3fv(loc, cnt, tr, f); else if (cols == 2 && rows == 4) glUniformMatrix2x4fv(loc, cnt, tr, f);
        else if (cols == 3 && rows == 2) glUniformMatrix3x2fv(loc, cnt, tr, f); else if (cols == 3 && rows == 4) glUniformMatrix3x4fv(loc, cnt, tr, f);
        else if (cols == 4 && rows == 2) glUniformMatrix4x2fv(loc, cnt, tr, f); else if (cols == 4 && rows == 3) glUniformMatrix4x3fv(loc, cnt, tr, f);
        break;
    }
    case OP_uniformuiv: {   // components, location, Uint32Array
        size_t n = 0; uint8_t *p = data_of(c, argv[4], &n); if (!p) break;
        const int k = I(2); const GLsizei cnt = (GLsizei)(n / 4 / (size_t)k); const GLuint *u = (const GLuint *)p;
        if (k == 1) glUniform1uiv(I(3), cnt, u); else if (k == 2) glUniform2uiv(I(3), cnt, u); else if (k == 3) glUniform3uiv(I(3), cnt, u); else glUniform4uiv(I(3), cnt, u);
        break;
    }
    case OP_vertexAttribIv: { size_t n = 0; uint8_t *p = data_of(c, argv[4], &n); if (!p || n < 16) break; if (I(2) == 0) glVertexAttribI4iv(U(3), (const GLint *)p); else glVertexAttribI4uiv(U(3), (const GLuint *)p); break; }
    case OP_fenceSync: { GLsync sy = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0); const int idn = ++g_sync_seq; g_syncs[idn] = sy; return JS_NewInt32(c, idn); }
    case OP_clientWaitSync: { auto it = g_syncs.find(I(2)); if (it == g_syncs.end()) return JS_NewUint32(c, 0x911C); return JS_NewUint32(c, glClientWaitSync(it->second, U(3) & GL_SYNC_FLUSH_COMMANDS_BIT, 0)); }
    case OP_deleteSync: { auto it = g_syncs.find(I(2)); if (it != g_syncs.end()) { glDeleteSync(it->second); g_syncs.erase(it); } break; }
    case OP_getSyncParameter: { auto it = g_syncs.find(I(2)); if (it == g_syncs.end()) return JS_NULL; GLint v = 0; GLsizei l = 0; glGetSynciv(it->second, U(3), 1, &l, &v); return JS_NewInt32(c, v); }
    default: break;
    }
    if (op == OP_clear || op == OP_drawArrays || op == OP_drawArraysInstanced) gc->dirty = true;
    if (op == OP_pixelStorei_gl) { if (U(2) == 0x9240) gc->flip = I(3) != 0; else if (U(2) == 0x9241) gc->premul = I(3) != 0; }
    return JS_UNDEFINED;
}
// the frames drawn since the last layout -> the canvas pictures (bottom-up GL rows flipped)
extern "C" int ppgl_publish(void) {
    int n = 0;
    for (auto &e : g_ctxs) {
        GLC *gc = e.second;
        if (!gc->dirty || !make_current(gc)) continue;
        gc->dirty = false;
        GLint fb = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb);
        glBindFramebuffer(GL_FRAMEBUFFER, gc->fbo);
        gc->px.resize((size_t)gc->w * gc->h * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, gc->w, gc->h, GL_RGBA, GL_UNSIGNED_BYTE, gc->px.data());
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fb);
        std::vector<unsigned char> row((size_t)gc->w * 4);
        for (int y = 0; y < gc->h / 2; y++) { unsigned char *a = &gc->px[(size_t)y * gc->w * 4], *b = &gc->px[(size_t)(gc->h - 1 - y) * gc->w * 4]; std::memcpy(row.data(), a, row.size()); std::memcpy(a, b, row.size()); std::memcpy(b, row.data(), row.size()); }
        ppweb_canvas_publish(gc->canvas, gc->px.data(), gc->w, gc->h);
        n++;
    }
    return n;
}
