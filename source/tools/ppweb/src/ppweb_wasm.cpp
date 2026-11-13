// ppweb_wasm.cpp (b51) - WebAssembly for the JS runtime on wasm3 (MIT, an interpreter: no JIT, fits the console).
// __N.wasm(op, ...): "compile" bytes -> module id + {imports, exports}; "instantiate" module id, [js functions for
// its function imports] -> instance id; "call" instance, export name, [args] -> result; "memory" instance -> an
// ArrayBuffer over the instance's linear memory (no copy; ask again after it grows); "global" get. Traps -> null +
// the reason in "error". Host imports are a trampoline that calls the JS function with the wasm values.
#include "psplay/quickjs_ng.h"
extern "C" {
#include "wasm3.h"
#include "m3_env.h"
}
#include <string>
#include <vector>
#include <map>
#include <cstring>

namespace {
struct WModule { std::vector<uint8_t> bytes; };
struct Inst;
struct Slot { Inst *in = nullptr; int idx = 0; IM3FuncType type = nullptr; };
struct Inst { IM3Environment env = nullptr; IM3Runtime rt = nullptr; IM3Module mod = nullptr; JSContext *c = nullptr; std::vector<JSValue> fns; std::vector<Slot *> slots; std::vector<uint8_t> bytes; };
std::map<int, WModule> g_mods;
std::map<int, Inst *> g_insts;
int g_mseq = 0, g_iseq = 0;
std::string g_err;
char sigch(uint8_t t) { return t == c_m3Type_i64 ? 'I' : t == c_m3Type_f32 ? 'f' : t == c_m3Type_f64 ? 'F' : 'i'; }
std::string sig_of(IM3FuncType ft) {
    std::string s; s += ft->numRets ? sigch(ft->types[0]) : 'v'; s += '(';
    for (u32 i = 0; i < ft->numArgs; i++) s += sigch(ft->types[ft->numRets + i]);
    return s + ')';
}
const char *tname(uint8_t t) { return t == c_m3Type_i64 ? "i64" : t == c_m3Type_f32 ? "f32" : t == c_m3Type_f64 ? "f64" : "i32"; }
JSValue to_js(JSContext *c, uint8_t t, const uint64_t *v) {
    switch (t) {
    case c_m3Type_i64: return JS_NewBigInt64(c, (int64_t)*v);
    case c_m3Type_f32: { float f; std::memcpy(&f, v, 4); return JS_NewFloat64(c, f); }
    case c_m3Type_f64: { double d; std::memcpy(&d, v, 8); return JS_NewFloat64(c, d); }
    default: return JS_NewInt32(c, (int32_t)(uint32_t)*v);
    }
}
void from_js(JSContext *c, uint8_t t, JSValueConst v, uint64_t *out) {
    *out = 0;
    switch (t) {
    case c_m3Type_i64: { int64_t x = 0; if (JS_IsBigInt(v)) JS_ToBigInt64(c, &x, v); else { double d = 0; JS_ToFloat64(c, &d, v); x = (int64_t)d; } *out = (uint64_t)x; break; }
    case c_m3Type_f32: { double d = 0; JS_ToFloat64(c, &d, v); float f = (float)d; std::memcpy(out, &f, 4); break; }
    case c_m3Type_f64: { double d = 0; JS_ToFloat64(c, &d, v); std::memcpy(out, &d, 8); break; }
    default: { int32_t x = 0; JS_ToInt32(c, &x, v); *out = (uint32_t)x; break; }
    }
}
// a host import: the wasm values (return slot first, then the args) -> the JS function -> the return slot
m3ApiRawFunction(trampoline) {
    Slot *s = static_cast<Slot *>(_ctx->userdata);
    Inst *in = s->in; JSContext *c = in->c; IM3FuncType ft = s->type;
    uint64_t *ret = ft->numRets ? _sp : nullptr;
    uint64_t *args = _sp + (ft->numRets ? 1 : 0);
    std::vector<JSValue> a;
    for (u32 i = 0; i < ft->numArgs; i++) a.push_back(to_js(c, ft->types[ft->numRets + i], &args[i]));
    JSValue r = JS_Call(c, in->fns[(size_t)s->idx], JS_UNDEFINED, (int)a.size(), a.data());
    for (auto &x : a) JS_FreeValue(c, x);
    if (JS_IsException(r)) { JSValue e = JS_GetException(c); const char *m = JS_ToCString(c, e); g_err = m ? m : "import threw"; if (m) JS_FreeCString(c, m); JS_FreeValue(c, e); return "[trap] host import threw"; }
    if (ret) from_js(c, ft->types[0], r, ret);
    JS_FreeValue(c, r);
    (void)runtime; (void)_mem;
    m3ApiSuccess();
}
std::string jstr(const std::string &s) { std::string o = "\""; for (char ch : s) { if (ch == '"' || ch == '\\') o += '\\'; if ((unsigned char)ch >= 32) o += ch; } return o + "\""; }
}

extern "C" JSValue ppweb_wasm_native(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {
    const char *ops = argc > 0 ? JS_ToCString(c, argv[0]) : nullptr;
    const std::string op = ops ? ops : ""; if (ops) JS_FreeCString(c, ops);
    auto I = [&](int i) { int v = 0; if (i < argc) JS_ToInt32(c, &v, argv[i]); return v; };
    auto S = [&](int i) { std::string r; if (i < argc) { const char *x = JS_ToCString(c, argv[i]); if (x) { r = x; JS_FreeCString(c, x); } } return r; };
    if (op == "error") return JS_NewString(c, g_err.c_str());
    if (op == "compile") {   // bytes -> [id, json {imports, exports}]
        size_t n = 0; uint8_t *p = argc > 1 ? JS_GetArrayBuffer(c, &n, argv[1]) : nullptr;
        if (!p) { JS_FreeValue(c, JS_GetException(c)); g_err = "not an ArrayBuffer"; return JS_NULL; }
        IM3Environment env = m3_NewEnvironment(); IM3Module mod = nullptr;
        std::vector<uint8_t> b(p, p + n);
        M3Result r = m3_ParseModule(env, &mod, b.data(), (uint32_t)b.size());
        if (r) { g_err = r; m3_FreeEnvironment(env); return JS_NULL; }
        std::string j = "{\"imports\":[";
        for (u32 i = 0; i < mod->numFuncImports; i++) { IM3Function f = &mod->functions[i]; if (i) j += ",";
            j += "{\"module\":" + jstr(f->import.moduleUtf8 ? f->import.moduleUtf8 : "") + ",\"name\":" + jstr(f->import.fieldUtf8 ? f->import.fieldUtf8 : "") + ",\"kind\":\"function\",\"sig\":" + jstr(sig_of(f->funcType)) + "}"; }
        j += "],\"exports\":[";
        for (u32 i = 0; i < mod->numExports; i++) { const M3Export &e = mod->exports[i]; if (i) j += ",";
            const char *k = e.kind == 0 ? "function" : e.kind == 1 ? "table" : e.kind == 2 ? "memory" : e.kind == 3 ? "global" : "other";
            j += "{\"name\":" + jstr(std::string(e.name, e.nameLength)) + ",\"kind\":\"" + k + "\"";
            if (e.kind == 0 && e.index < mod->numFunctions) { IM3FuncType ft = mod->functions[e.index].funcType; j += ",\"sig\":" + jstr(sig_of(ft)) + ",\"args\":["; for (u32 a = 0; a < ft->numArgs; a++) { if (a) j += ","; j += std::string("\"") + tname(ft->types[ft->numRets + a]) + "\""; } j += "],\"ret\":\"" + std::string(ft->numRets ? tname(ft->types[0]) : "") + "\""; }
            j += "}"; }
        j += "]}";
        m3_FreeModule(mod); m3_FreeEnvironment(env);
        const int id = ++g_mseq; g_mods[id].bytes = std::move(b);
        JSValue a = JS_NewArray(c); JS_SetPropertyUint32(c, a, 0, JS_NewInt32(c, id)); JS_SetPropertyUint32(c, a, 1, JS_NewString(c, j.c_str()));
        return a;
    }
    if (op == "instantiate") {   // module id, [functions for the function imports, in order], stack KB
        auto mit = g_mods.find(I(1));
        if (mit == g_mods.end()) { g_err = "no such module"; return JS_NULL; }
        Inst *in = new Inst(); in->c = c; in->bytes = mit->second.bytes;
        in->env = m3_NewEnvironment();
        const int stack_kb = argc > 3 ? std::max(64, std::min(I(3), 8192)) : 1024;
        in->rt = m3_NewRuntime(in->env, (uint32_t)stack_kb * 1024, nullptr);
        M3Result r = m3_ParseModule(in->env, &in->mod, in->bytes.data(), (uint32_t)in->bytes.size());
        if (!r) r = m3_LoadModule(in->rt, in->mod);
        if (!r && argc > 2 && JS_IsArray(argv[2])) {
            for (u32 i = 0; i < in->mod->numFuncImports && !r; i++) {
                IM3Function f = &in->mod->functions[i];
                JSValue fn = JS_GetPropertyUint32(c, argv[2], i);
                if (!JS_IsFunction(c, fn)) { JS_FreeValue(c, fn); g_err = std::string("import not a function: ") + (f->import.moduleUtf8 ? f->import.moduleUtf8 : "") + "." + (f->import.fieldUtf8 ? f->import.fieldUtf8 : ""); r = "import"; break; }
                in->fns.push_back(fn);
                Slot *s = new Slot(); s->in = in; s->idx = (int)in->fns.size() - 1; s->type = f->funcType; in->slots.push_back(s);
                r = m3_LinkRawFunctionEx(in->mod, f->import.moduleUtf8, f->import.fieldUtf8, sig_of(f->funcType).c_str(), &trampoline, s);
                if (r == m3Err_functionLookupFailed) r = nullptr;
            }
        }
        if (!r) r = m3_RunStart(in->mod);
        if (r) {
            if (g_err.empty() || std::strcmp(r, "import")) { g_err = r; M3ErrorInfo info; m3_GetErrorInfo(in->rt, &info); if (info.message) g_err += std::string(": ") + info.message; }
            for (auto &fn : in->fns) JS_FreeValue(c, fn);
            for (auto *s : in->slots) delete s;
            m3_FreeRuntime(in->rt); m3_FreeEnvironment(in->env); delete in;
            return JS_NULL;
        }
        const int id = ++g_iseq; g_insts[id] = in;
        return JS_NewInt32(c, id);
    }
    auto iit = g_insts.find(I(1));
    if (iit == g_insts.end()) { g_err = "no such instance"; return JS_NULL; }
    Inst *in = iit->second;
    if (op == "call") {   // instance, export name, [args]
        IM3Function f = nullptr;
        M3Result r = m3_FindFunction(&f, in->rt, S(2).c_str());
        if (r) { g_err = r; return JS_NULL; }
        const u32 na = m3_GetArgCount(f), nr = m3_GetRetCount(f);
        std::vector<uint64_t> vals(na + 1, 0); std::vector<const void *> ptrs(na);
        for (u32 i = 0; i < na; i++) { JSValue v = argc > 3 ? JS_GetPropertyUint32(c, argv[3], i) : JS_UNDEFINED; from_js(c, (uint8_t)m3_GetArgType(f, i), v, &vals[i]); JS_FreeValue(c, v); ptrs[i] = &vals[i]; }
        g_err.clear();
        r = m3_Call(f, na, ptrs.data());
        if (r) { if (g_err.empty()) { g_err = r; M3ErrorInfo info; m3_GetErrorInfo(in->rt, &info); if (info.message) g_err += std::string(": ") + info.message; } return JS_NULL; }
        if (!nr) return JS_UNDEFINED;
        uint64_t out = 0; const void *op2[1] = {&out};
        r = m3_GetResults(f, 1, op2);
        if (r) { g_err = r; return JS_NULL; }
        JSValue res = to_js(c, (uint8_t)m3_GetRetType(f, 0), &out);
        JSValue box = JS_NewArray(c); JS_SetPropertyUint32(c, box, 0, res);   // [value]: undefined / null stay distinct
        return box;
    }
    if (op == "memory") {   // the linear memory, as an ArrayBuffer over it (no copy)
        size_t sz = 0;
        uint8_t *p = m3_GetMemory(in->mod, &sz, 0);
        if (!p) return JS_NULL;
        return JS_NewArrayBuffer(c, p, sz, 0, nullptr, nullptr, false);   // fixed length, not managed by QuickJS (wasm3 owns it)
    }
    if (op == "global") {
        IM3Global g = m3_FindGlobal(in->mod, S(2).c_str());
        if (!g) return JS_NULL;
        M3TaggedValue v; if (m3_GetGlobal(g, &v)) return JS_NULL;
        uint64_t raw = 0; std::memcpy(&raw, &v.value, sizeof v.value < 8 ? sizeof v.value : 8);
        return to_js(c, (uint8_t)v.type, &raw);
    }
    if (op == "free") {
        for (auto &fn : in->fns) JS_FreeValue(c, fn);
        for (auto *s : in->slots) delete s;
        m3_FreeRuntime(in->rt); m3_FreeEnvironment(in->env); delete in; g_insts.erase(iit);
        return JS_UNDEFINED;
    }
    return JS_NULL;
}

// b51: free every live instance and module (called by ppjs_shutdown so the JS functions the host-import trampoline
// holds are released before JS_FreeRuntime; otherwise QuickJS asserts on live objects at teardown)
extern "C" void ppwasm_free_all(JSContext *c) {
    for (auto &e : g_insts) {
        Inst *in = e.second;
        if (!in) continue;
        for (auto &fn : in->fns) JS_FreeValue(in->c ? in->c : c, fn);
        for (auto *s2 : in->slots) delete s2;
        if (in->rt) m3_FreeRuntime(in->rt);
        if (in->env) m3_FreeEnvironment(in->env);
        delete in;
    }
    g_insts.clear();
    g_mods.clear();
}
