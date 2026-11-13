// host harness: QuickJS-ng + ppweb's WebGL (EGL surfaceless Mesa) running a module
#include "psplay/quickjs_ng.h"
extern "C" {
#include "quickjs-libc.h"
}
#include <cstdio>
#include <cstring>
#include <string>
#include <fstream>
#include <sstream>
#include <vector>
#include <cmath>
extern "C" JSValue ppweb_webgl_native(JSContext *c, JSValueConst, int argc, JSValueConst *argv);
extern "C" JSValue ppweb_webaudio_native(JSContext *c, JSValueConst, int argc, JSValueConst *argv);
extern "C" void ppwa_mix(float *out, int frames);
static JSValue mix_test(JSContext *c, JSValueConst, int argc, JSValueConst *argv) {   // pull frames from the mixer: [rmsL, rmsR]
    int32_t n = 4800; if (argc) JS_ToInt32(c, &n, argv[0]); std::vector<float> b((size_t)n * 2, 0.0f); ppwa_mix(b.data(), n);
    double l = 0, r = 0; for (int i = 0; i < n; ++i) { l += b[i * 2] * b[i * 2]; r += b[i * 2 + 1] * b[i * 2 + 1]; }
    JSValue a = JS_NewArray(c); JS_SetPropertyUint32(c, a, 0, JS_NewFloat64(c, std::sqrt(l / n))); JS_SetPropertyUint32(c, a, 1, JS_NewFloat64(c, std::sqrt(r / n))); return a;
}
extern "C" void ppweb_canvas_publish(int, const unsigned char *, int, int) {}
extern "C" int ppweb_image_rgba(const char *, const unsigned char **, int *, int *) { return 0; }
static std::string slurp(const char *p) { std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str(); }
int main(int argc, char **argv) {
    JSRuntime *rt = JS_NewRuntime(); JS_SetMaxStackSize(rt, 8 << 20);
    js_std_init_handlers(rt);
    JSContext *c = JS_NewContext(rt);
    js_std_add_helpers(c, 0, nullptr);
    js_init_module_std(c, "qjs:std"); js_init_module_os(c, "qjs:os");
    JS_SetModuleLoaderFunc2(rt, nullptr, js_module_loader, js_module_check_attributes, nullptr);
    JSValue g = JS_GetGlobalObject(c), n = JS_NewObject(c);
    JS_SetPropertyStr(c, n, "gl", JS_NewCFunction(c, ppweb_webgl_native, "gl", 0));
    JS_SetPropertyStr(c, n, "webaudio", JS_NewCFunction(c, ppweb_webaudio_native, "webaudio", 0));
    JS_SetPropertyStr(c, n, "mixTest", JS_NewCFunction(c, mix_test, "mixTest", 1));
    JS_SetPropertyStr(c, g, "__N", n);
    const char *prelude = "globalThis.self = globalThis; globalThis.window = globalThis; let __cid = 0; globalThis.__ppCanvasNewId = () => ++__cid;"
                          "globalThis.navigator = { userAgent: 'ppweb' }; globalThis.requestAnimationFrame = () => 0; globalThis.cancelAnimationFrame = () => {};"
                          "globalThis.document = { createElementNS() { return { style: {}, getContext() { return null; }, addEventListener() {} }; } };";
    JSValue r = JS_Eval(c, prelude, strlen(prelude), "<prelude>", JS_EVAL_TYPE_GLOBAL); if (JS_IsException(r)) js_std_dump_error(c); JS_FreeValue(c, r);
    const std::string wg = slurp(argv[1]);
    r = JS_Eval(c, wg.c_str(), wg.size(), argv[1], JS_EVAL_TYPE_GLOBAL); if (JS_IsException(r)) js_std_dump_error(c); JS_FreeValue(c, r);
    const std::string mod = slurp(argv[2]);
    r = JS_Eval(c, mod.c_str(), mod.size(), argv[2], JS_EVAL_TYPE_MODULE);
    if (JS_IsException(r)) js_std_dump_error(c);
    else { r = js_std_await(c, r); if (JS_IsException(r)) js_std_dump_error(c); }
    JS_FreeValue(c, r);
    js_std_loop(c);
    JS_FreeValue(c, g);
    return 0;
}
