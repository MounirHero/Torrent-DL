// ppweb_dom.cpp — the QuickJS DOM over litehtml (Fase 3-5).
// document: querySelector(All), getElementById, createElement, createTextNode, body, title, cookie, addEventListener.
// Element: textContent / innerHTML (get + set), value, id, className, tagName, style.* (writes the style attribute),
// getAttribute / setAttribute / removeAttribute, appendChild, parentElement, children, addEventListener, click(), onclick.
// Events: 'click' bubbles from the target up (listeners + onclick attributes, preventDefault, stopPropagation);
// DOMContentLoaded and load after the page scripts. Timers, fetch() (Promise), requestAnimationFrame, location, navigator.
// Elements are handed to JS as handles; identity (for listeners) is the element pointer (__key).
#include "litehtml.h"
#include "psplay/quickjs_ng.h"
#include <string>
#include <vector>
#include <map>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace ppweb { extern std::shared_ptr<litehtml::document> &dom_document(); }
extern "C" void ppweb_media_play(void *element);   // Fase 8: container

extern "C" {
typedef int (*dom_fetch_fn)(const char *url, char **body, int *len);
typedef int (*dom_cookie_get_fn)(const char *url, char *out, int cap);
typedef void (*dom_cookie_set_fn)(const char *url, const char *cookie);
typedef int (*dom_req_fn)(const char *method, const char *url, const char *body, const char *headers, int *status, char **out, int *len);
}

namespace {
JSRuntime *g_rt = nullptr;
JSContext *g_ctx = nullptr;
JSClassID g_el_class;
std::vector<litehtml::element::ptr> g_els;   // handle -> element
std::vector<std::string> g_log;
bool g_dirty = false;
struct Timer { int id; JSValue fn; double due, every; };
std::vector<Timer> g_timers;
int g_timer_seq = 1;
double g_now_ms = 0;
std::string g_location;
dom_fetch_fn g_dom_fetch = nullptr;
dom_cookie_get_fn g_ck_get = nullptr;
dom_cookie_set_fn g_ck_set = nullptr;
dom_req_fn g_req = nullptr;

// Fase 7: compiled scripts kept by content hash (the same library on every page of a site is parsed once per session);
// 48 MB at most, the oldest entries go first
struct Compiled { std::vector<uint8_t> bc; uint64_t seq; };
std::map<uint64_t, Compiled> g_bc;
std::size_t g_bc_bytes = 0;
uint64_t g_bc_seq = 0;
uint64_t fnv64(const char *s, std::size_t n) { uint64_t h = 1469598103934665603ULL; for (std::size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ULL; } return h ^ n; }
JSValue eval_cached(const char *src) {
    const std::size_t n = std::strlen(src);
    if (n < 4096) return JS_Eval(g_ctx, src, n, "<page>", JS_EVAL_TYPE_GLOBAL);
    const uint64_t k = fnv64(src, n);
    auto it = g_bc.find(k);
    if (it != g_bc.end()) {
        it->second.seq = ++g_bc_seq;
        JSValue fn = JS_ReadObject(g_ctx, it->second.bc.data(), it->second.bc.size(), JS_READ_OBJ_BYTECODE);
        if (!JS_IsException(fn)) return JS_EvalFunction(g_ctx, fn);
        JS_FreeValue(g_ctx, JS_GetException(g_ctx));
        g_bc_bytes -= it->second.bc.size();
        g_bc.erase(it);
    }
    JSValue fn = JS_Eval(g_ctx, src, n, "<page>", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(fn)) return fn;
    std::size_t sz = 0;
    uint8_t *buf = JS_WriteObject(g_ctx, &sz, fn, JS_WRITE_OBJ_BYTECODE);
    if (buf && sz > 0 && sz < (8u << 20)) {
        while (g_bc_bytes + sz > (48u << 20) && !g_bc.empty()) {
            auto old = g_bc.begin();
            for (auto i = g_bc.begin(); i != g_bc.end(); ++i) if (i->second.seq < old->second.seq) old = i;
            g_bc_bytes -= old->second.bc.size();
            g_bc.erase(old);
        }
        g_bc[k] = Compiled{std::vector<uint8_t>(buf, buf + sz), ++g_bc_seq};
        g_bc_bytes += sz;
    }
    if (buf) js_free(g_ctx, buf);
    return JS_EvalFunction(g_ctx, fn);
}
void run_jobs() { JSContext *c = nullptr; for (int i = 0; i < 256 && JS_ExecutePendingJob(g_rt, &c) > 0; i++) {} }
void log_exception(const char *where) {
    JSValue e = JS_GetException(g_ctx);
    const char *s = JS_ToCString(g_ctx, e);
    if (s) { g_log.push_back(std::string("JS error (") + where + "): " + s); JS_FreeCString(g_ctx, s); }
    JS_FreeValue(g_ctx, e);
}
litehtml::element::ptr el_of(JSValueConst v) {
    if (!JS_IsObject(v)) return nullptr;
    int64_t h = -1;
    JSValue hv = JS_GetPropertyStr(g_ctx, v, "__h");
    if (JS_IsUndefined(hv)) { JS_FreeValue(g_ctx, hv); return nullptr; }
    JS_ToInt64(g_ctx, &h, hv);
    JS_FreeValue(g_ctx, hv);
    if (h < 0 || h >= (int64_t)g_els.size()) return nullptr;
    return g_els[h];
}
JSValue wrap_el(litehtml::element::ptr el) {
    if (!el) return JS_NULL;
    g_els.push_back(el);
    JSValue o = JS_NewObjectClass(g_ctx, g_el_class);
    JS_SetPropertyStr(g_ctx, o, "__h", JS_NewInt64(g_ctx, (int64_t)g_els.size() - 1));
    return o;
}
std::string arg_str(JSContext *ctx, int argc, JSValueConst *argv, int i) {
    if (i >= argc) return std::string();
    const char *s = JS_ToCString(ctx, argv[i]);
    std::string r = s ? s : "";
    if (s) JS_FreeCString(ctx, s);
    return r;
}
void restyle(litehtml::element::ptr) { g_dirty = true; }   // the container restyles + rebuilds after the scripts

// ---- natives (all take the element as the first argument; the JS prelude puts them on the prototype)
JSValue n_key(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) { auto e = argc ? el_of(argv[0]) : nullptr; return JS_NewFloat64(ctx, e ? (double)(uintptr_t)e.get() : 0.0); }
JSValue n_text(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) { auto e = argc ? el_of(argv[0]) : nullptr; std::string t; if (e) e->get_text(t); return JS_NewString(ctx, t.c_str()); }
JSValue n_set_html(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto e = argc ? el_of(argv[0]) : nullptr;
    auto doc = ppweb::dom_document();
    if (!e || !doc) return JS_UNDEFINED;
    const std::string html = arg_str(ctx, argc, argv, 1);
    bool replace = argc > 2 && JS_ToBool(ctx, argv[2]);
    doc->append_children_from_string(*e, html.c_str(), replace);
    restyle(e);
    return JS_UNDEFINED;
}
JSValue n_getattr(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto e = argc ? el_of(argv[0]) : nullptr;
    const std::string n = arg_str(ctx, argc, argv, 1);
    const char *v = e ? e->get_attr(n.c_str()) : nullptr;
    return v ? JS_NewString(ctx, v) : JS_NULL;
}
JSValue n_setattr(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto e = argc ? el_of(argv[0]) : nullptr;
    if (!e) return JS_UNDEFINED;
    const std::string n = arg_str(ctx, argc, argv, 1), v = arg_str(ctx, argc, argv, 2);
    e->set_attr(n.c_str(), v.c_str());
    if (n == "style" || n == "class" || n == "id" || n == "hidden" || n == "value" || n == "src" || n == "href") restyle(e);
    return JS_UNDEFINED;
}
JSValue n_tag(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto e = argc ? el_of(argv[0]) : nullptr;
    const char *t = e ? e->get_tagName() : nullptr;
    std::string u = t ? t : "";
    for (char &c : u) c = (char)std::toupper((unsigned char)c);
    return JS_NewString(ctx, u.c_str());
}
JSValue n_parent(JSContext *, JSValueConst, int argc, JSValueConst *argv) { auto e = argc ? el_of(argv[0]) : nullptr; return e && e->parent() ? wrap_el(e->parent()) : JS_NULL; }
JSValue n_children(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue arr = JS_NewArray(ctx);
    auto e = argc ? el_of(argv[0]) : nullptr;
    uint32_t i = 0;
    if (e) for (auto &c : e->children()) if (c && !c->is_text() && c->get_tagName() && c->get_tagName()[0]) JS_SetPropertyUint32(ctx, arr, i++, wrap_el(c));
    return arr;
}
JSValue n_query(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {   // (scope|null, selector, all)
    auto doc = ppweb::dom_document();
    if (!doc || !doc->root()) return argc > 2 && JS_ToBool(ctx, argv[2]) ? JS_NewArray(ctx) : JS_NULL;
    auto scope = argc ? el_of(argv[0]) : nullptr;
    if (!scope) scope = doc->root();
    const std::string sel = arg_str(ctx, argc, argv, 1);
    const bool all = argc > 2 && JS_ToBool(ctx, argv[2]);
    litehtml::elements_list r;
    // litehtml takes one selector at a time: a comma list is split here
    std::size_t a = 0;
    while (a <= sel.size()) {
        std::size_t b = sel.find(',', a);
        std::string one = sel.substr(a, b == std::string::npos ? std::string::npos : b - a);
        while (!one.empty() && one.front() == ' ') one.erase(0, 1);
        while (!one.empty() && one.back() == ' ') one.pop_back();
        if (!one.empty()) { auto l = scope->select_all(one); r.insert(r.end(), l.begin(), l.end()); }
        if (b == std::string::npos) break;
        a = b + 1;
    }
    if (!all) return r.empty() ? JS_NULL : wrap_el(r.front());
    JSValue arr = JS_NewArray(ctx);
    uint32_t i = 0;
    for (auto &x : r) JS_SetPropertyUint32(ctx, arr, i++, wrap_el(x));
    return arr;
}
JSValue n_root(JSContext *, JSValueConst, int, JSValueConst *) { auto d = ppweb::dom_document(); return d && d->root() ? wrap_el(d->root()) : JS_NULL; }
JSValue n_log(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string line;
    for (int i = 0; i < argc; i++) { line += arg_str(ctx, argc, argv, i); line += ' '; }
    g_log.push_back(line);
    return JS_UNDEFINED;
}
JSValue n_timer(JSContext *ctx, int argc, JSValueConst *argv, bool repeat) {
    if (argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_NewInt32(ctx, 0);
    double ms = 0;
    if (argc > 1) JS_ToFloat64(ctx, &ms, argv[1]);
    if (ms < 0) ms = 0;
    Timer t{g_timer_seq++, JS_DupValue(ctx, argv[0]), g_now_ms + ms, repeat ? (ms < 16 ? 16 : ms) : -1};
    g_timers.push_back(t);
    return JS_NewInt32(ctx, t.id);
}
JSValue n_set_timeout(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) { return n_timer(ctx, argc, argv, false); }
JSValue n_set_interval(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) { return n_timer(ctx, argc, argv, true); }
JSValue n_clear_timer(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    int id = 0;
    if (argc > 0) JS_ToInt32(ctx, &id, argv[0]);
    for (auto it = g_timers.begin(); it != g_timers.end(); ++it) if (it->id == id) { JS_FreeValue(ctx, it->fn); g_timers.erase(it); break; }
    return JS_UNDEFINED;
}
std::string absolute(std::string url) {
    if (url.empty() || url.rfind("http", 0) == 0 || g_location.empty()) return url;
    if (url.rfind("//", 0) == 0) return g_location.substr(0, g_location.find(':') + 1) + url;
    if (url[0] == '/') { std::size_t p = g_location.find("://"); std::size_t sl = p == std::string::npos ? std::string::npos : g_location.find('/', p + 3); return (sl == std::string::npos ? g_location : g_location.substr(0, sl)) + url; }
    std::size_t sl = g_location.find_last_of('/');
    return (sl == std::string::npos ? g_location : g_location.substr(0, sl + 1)) + url;
}
JSValue n_fetch_sync(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    if (!g_dom_fetch) return JS_NewString(ctx, "");
    const std::string url = absolute(arg_str(ctx, argc, argv, 0));
    char *b = nullptr; int n = 0;
    JSValue r = (g_dom_fetch(url.c_str(), &b, &n) && b) ? JS_NewStringLen(ctx, b, (size_t)n) : JS_NewString(ctx, "");
    if (b) std::free(b);
    return r;
}
JSValue n_request(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue arr = JS_NewArray(ctx);
    const std::string m = arg_str(ctx, argc, argv, 0), url = absolute(arg_str(ctx, argc, argv, 1)), body = arg_str(ctx, argc, argv, 2), hdr = arg_str(ctx, argc, argv, 3);
    int st = 0, n = 0; char *b = nullptr;
    if (g_req) g_req(m.c_str(), url.c_str(), body.c_str(), hdr.c_str(), &st, &b, &n);
    else if (g_dom_fetch && (m.empty() || m == "GET")) { if (g_dom_fetch(url.c_str(), &b, &n)) st = 200; }
    JS_SetPropertyUint32(ctx, arr, 0, JS_NewInt32(ctx, st));
    JS_SetPropertyUint32(ctx, arr, 1, b ? JS_NewStringLen(ctx, b, (size_t)n) : JS_NewString(ctx, ""));
    if (b) std::free(b);
    return arr;
}
JSValue n_media_play(JSContext *, JSValueConst, int argc, JSValueConst *argv) { auto e = argc ? el_of(argv[0]) : nullptr; if (e) ppweb_media_play(e.get()); return JS_UNDEFINED; }
JSValue n_cookie_get(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    char buf[4096] = "";
    if (g_ck_get) g_ck_get(g_location.c_str(), buf, sizeof buf);
    return JS_NewString(ctx, buf);
}
JSValue n_cookie_set(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    if (g_ck_set) g_ck_set(g_location.c_str(), arg_str(ctx, argc, argv, 0).c_str());
    return JS_UNDEFINED;
}

// the DOM in JS, over the natives (configurable accessors, so pages can extend them)
const char *kPrelude = R"JS(
(function(){
var P = __proto;
function acc(n, g, s){ Object.defineProperty(P, n, {get:g, set:s, configurable:true}); }
acc('textContent', function(){ return __text(this); }, function(v){ var t=String(v==null?'':v).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;'); __set_html(this, t, true); });
acc('innerText', function(){ return __text(this); }, function(v){ this.textContent = v; });
acc('innerHTML', function(){ return __text(this); }, function(v){ __set_html(this, String(v==null?'':v), true); });
acc('value', function(){ var v=__getattr(this,'value'); return v==null?'':v; }, function(v){ __setattr(this,'value',String(v)); });
acc('id', function(){ return __getattr(this,'id')||''; }, function(v){ __setattr(this,'id',String(v)); });
acc('className', function(){ return __getattr(this,'class')||''; }, function(v){ __setattr(this,'class',String(v)); });
acc('tagName', function(){ return __tag(this); });
acc('nodeName', function(){ return __tag(this); });
acc('parentElement', function(){ return __parent(this); });
acc('parentNode', function(){ return __parent(this); });
acc('children', function(){ return __children(this); });
acc('firstElementChild', function(){ var c=__children(this); return c.length?c[0]:null; });
acc('href', function(){ return __getattr(this,'href')||''; }, function(v){ __setattr(this,'href',String(v)); });
acc('src', function(){ return __getattr(this,'src')||''; }, function(v){ __setattr(this,'src',String(v)); });
acc('hidden', function(){ return __getattr(this,'hidden')!=null; }, function(v){ var s=__getattr(this,'style')||''; s=s.replace(/display\s*:\s*none;?/g,''); __setattr(this,'style', v ? s+';display:none' : s); });
acc('classList', function(){ var el=this; function L(){ return (__getattr(el,'class')||'').split(/\s+/).filter(Boolean); }
  return { add:function(){ var l=L(); for(var i=0;i<arguments.length;i++) if(l.indexOf(arguments[i])<0) l.push(arguments[i]); __setattr(el,'class',l.join(' ')); },
           remove:function(){ var a=[].slice.call(arguments); __setattr(el,'class',L().filter(function(x){return a.indexOf(x)<0;}).join(' ')); },
           toggle:function(c){ var l=L(); var i=l.indexOf(c); if(i<0) l.push(c); else l.splice(i,1); __setattr(el,'class',l.join(' ')); return i<0; },
           contains:function(c){ return L().indexOf(c)>=0; } }; });
acc('style', function(){ var el=this; return new Proxy({}, {
  get:function(t,k){ var m=(__getattr(el,'style')||'').match(new RegExp('(?:^|;)\\s*'+String(k).replace(/[A-Z]/g,function(c){return '-'+c.toLowerCase();})+'\\s*:\\s*([^;]*)')); return m?m[1].trim():''; },
  set:function(t,k,v){ var name=String(k).replace(/[A-Z]/g,function(c){return '-'+c.toLowerCase();}); var s=(__getattr(el,'style')||'').split(';').filter(function(x){return x.trim() && x.split(':')[0].trim()!=name;}); if(v!==''&&v!=null) s.push(name+':'+v); __setattr(el,'style',s.join(';')); return true; } }); });
P.getAttribute = function(n){ return __getattr(this, String(n)); };
P.setAttribute = function(n,v){ __setattr(this, String(n), String(v)); };
P.removeAttribute = function(n){ __setattr(this, String(n), ''); };
P.hasAttribute = function(n){ return __getattr(this, String(n)) != null; };
P.querySelector = function(s){ return __query(this, String(s), false); };
P.querySelectorAll = function(s){ return __query(this, String(s), true); };
P.getElementsByTagName = function(t){ return __query(this, String(t), true); };
P.getElementsByClassName = function(c){ return __query(this, '.'+String(c).trim().split(/\s+/).join('.'), true); };
P.appendChild = function(c){ if(c && c.__virt){ __set_html(this, c.__html(), false); return c; } if(c && c.__text!==undefined){ __set_html(this, String(c.__text).replace(/</g,'&lt;'), false); return c; } return c; };
P.append = function(){ for(var i=0;i<arguments.length;i++){ var a=arguments[i]; if(typeof a==='string') __set_html(this, a.replace(/</g,'&lt;'), false); else this.appendChild(a); } };
P.insertAdjacentHTML = function(pos, h){ __set_html(this, String(h), false); };
P.addEventListener = function(t,f){ var k=__key(this)+':'+t; (__L[k]=__L[k]||[]).push(f); };
P.removeEventListener = function(t,f){ var k=__key(this)+':'+t; if(__L[k]) __L[k]=__L[k].filter(function(x){return x!==f;}); };
P.click = function(){ __dispatch([this].concat(__ancestors(this)), 'click'); };
P.focus = function(){}; P.blur = function(){};
P.play = function(){ __media_play(this); return Promise.resolve(); };   // Fase 8: <video> / <audio> -> PS Play's player
P.pause = function(){}; P.load = function(){}; P.canPlayType = function(t){ return /mp4|webm|mpegurl|mpeg|ogg|aac/i.test(String(t)) ? 'maybe' : ''; };
P.getBoundingClientRect = function(){ return {x:0,y:0,top:0,left:0,width:0,height:0,right:0,bottom:0}; };
P.closest = function(s){ for(var e=this;e;e=__parent(e)){ var m=__query(__parent(e)||null, s, true); for(var i=0;i<m.length;i++) if(__key(m[i])===__key(e)) return e; } return null; };
})();
var __L = {};
function __ancestors(e){ var a=[]; for(var p=__parent(e); p; p=__parent(p)) a.push(p); return a; }
function __dispatch(chain, type, key){
  var ev = { type:type, target:chain[0], currentTarget:null, defaultPrevented:false, _stop:false, bubbles:true, key:key||'', code:key||'',
             keyCode:(key==='Enter'?13:key==='Escape'?27:key==='Backspace'?8:key==='Tab'?9:(key&&key.length===1?key.toUpperCase().charCodeAt(0):0)),
             preventDefault:function(){ this.defaultPrevented=true; }, stopPropagation:function(){ this._stop=true; } };
  for (var i=0;i<chain.length && !ev._stop;i++){
    var el=chain[i]; ev.currentTarget=el;
    var ls=__L[__key(el)+':'+type]; if(ls) ls.slice().forEach(function(f){ try{ f.call(el, ev); }catch(e){ console.log('handler error', e); } });
    var attr=el.getAttribute('on'+type); if(attr){ try{ if((new Function('event', attr)).call(el, ev)===false) ev.preventDefault(); }catch(e){ console.log('on'+type+' error', e); } }
  }
  ['document:','window:'].forEach(function(p){ var dl=__L[p+type]; if(dl && !ev._stop) dl.slice().forEach(function(f){ try{ f(ev); }catch(e){ console.log(type+' handler', e); } }); });
  return ev.defaultPrevented;
}
function __fire(type){ ['document:','window:'].forEach(function(p){ var ls=__L[p+type]; if(ls) ls.slice().forEach(function(f){ try{ f({type:type}); }catch(e){ console.log(type+' handler error', e); } }); }); }
var document = {
  querySelector:function(s){ return __query(null, String(s), false); },
  querySelectorAll:function(s){ return __query(null, String(s), true); },
  getElementById:function(i){ return __query(null, '#'+String(i), false); },
  getElementsByTagName:function(t){ return __query(null, String(t), true); },
  getElementsByClassName:function(c){ return __query(null, '.'+String(c).trim().split(/\s+/).join('.'), true); },
  createElement:function(t){ return { __virt:true, tagName:String(t).toUpperCase(), _a:{}, _c:[], _t:'',
      setAttribute:function(n,v){ this._a[n]=String(v); }, getAttribute:function(n){ return this._a[n]; },
      appendChild:function(c){ this._c.push(c); return c; }, append:function(){ for(var i=0;i<arguments.length;i++) this._c.push(arguments[i]); },
      set textContent(v){ this._t=String(v); this._c=[]; }, get textContent(){ return this._t; },
      set innerHTML(v){ this._h=String(v); this._c=[]; }, set className(v){ this._a['class']=String(v); }, set id(v){ this._a.id=String(v); },
      set href(v){ this._a.href=String(v); }, set src(v){ this._a.src=String(v); }, style:{},
      addEventListener:function(){},
      __html:function(){ var s='<'+this.tagName.toLowerCase(); var st=[]; for(var k in this.style) st.push(k.replace(/[A-Z]/g,function(c){return '-'+c.toLowerCase();})+':'+this.style[k]);
        if(st.length) this._a.style=(this._a.style?this._a.style+';':'')+st.join(';');
        for(var k in this._a) s+=' '+k+'="'+String(this._a[k]).replace(/"/g,'&quot;')+'"'; s+='>';
        s+= this._h!==undefined ? this._h : this._t.replace(/</g,'&lt;');
        this._c.forEach(function(c){ s+= typeof c==='string' ? c.replace(/</g,'&lt;') : c.__virt ? c.__html() : c.__text!==undefined ? String(c.__text).replace(/</g,'&lt;') : ''; });
        return s+'</'+this.tagName.toLowerCase()+'>'; } }; },
  createTextNode:function(t){ return { __text:String(t) }; },
  createDocumentFragment:function(){ return document.createElement('span'); },
  addEventListener:function(t,f){ (__L['document:'+t]=__L['document:'+t]||[]).push(f); },
  removeEventListener:function(){},
  get body(){ return __query(null,'body',false); },
  get head(){ return __query(null,'head',false); },
  get documentElement(){ return __root(); },
  get title(){ var t=__query(null,'title',false); return t?t.textContent:''; },
  set title(v){},
  get cookie(){ return __cookie_get(); },
  set cookie(v){ __cookie_set(String(v)); },
  readyState:'loading'
};
var window = this; window.document = document;
window.addEventListener = function(t,f){ (__L['window:'+t]=__L['window:'+t]||[]).push(f); };
window.removeEventListener = function(){};
var console = { log:__log, warn:__log, error:__log, info:__log, debug:function(){} };
var setTimeout=__set_timeout, setInterval=__set_interval, clearTimeout=__clear_timer, clearInterval=__clear_timer;
function requestAnimationFrame(f){ return setTimeout(function(){ f(Date.now()); }, 16); }
var cancelAnimationFrame = __clear_timer;
function __hdrs(h){ var s=''; if(!h) return s; if(typeof h.forEach==='function' && !(h instanceof Array)){ h.forEach(function(v,k){ s+=k+': '+v+'\r\n'; }); return s; }
  for(var k in h) s+=k+': '+h[k]+'\r\n'; return s; }
function Headers(i){ this._m={}; if(i) for(var k in i) this._m[k.toLowerCase()]=String(i[k]); }
Headers.prototype.get=function(k){ var v=this._m[String(k).toLowerCase()]; return v===undefined?null:v; };
Headers.prototype.set=function(k,v){ this._m[String(k).toLowerCase()]=String(v); };
Headers.prototype.append=Headers.prototype.set;
Headers.prototype.forEach=function(f){ for(var k in this._m) f(this._m[k],k); };
function fetch(u, opt){ opt=opt||{}; var url=String(u&&u.url?u.url:u);
  return new Promise(function(res, rej){ setTimeout(function(){
    var body = opt.body==null ? '' : (typeof opt.body==='string' ? opt.body : JSON.stringify(opt.body));
    var hd = opt.headers instanceof Headers ? opt.headers : new Headers(opt.headers||{});
    var r=__request(String(opt.method||'GET').toUpperCase(), url, body, __hdrs(hd)); var st=r[0], t=r[1];
    if(!st){ rej(new TypeError('Failed to fetch')); return; }
    res({ ok:st>=200&&st<300, status:st, statusText:'', url:url, headers:new Headers({}),
          text:function(){ return Promise.resolve(t); }, json:function(){ return Promise.resolve(JSON.parse(t)); },
          clone:function(){ return this; } }); }, 0); }); }
function XMLHttpRequest(){ this.readyState=0; this.status=0; this.responseText=''; this.response=''; this._h={}; this.onreadystatechange=null; this.onload=null; this.onerror=null; this._l={}; }
XMLHttpRequest.prototype.open=function(m,u,a){ this._m=String(m||'GET').toUpperCase(); this._u=String(u); this._async=a!==false; this.readyState=1; };
XMLHttpRequest.prototype.setRequestHeader=function(k,v){ this._h[k]=v; };
XMLHttpRequest.prototype.getResponseHeader=function(){ return null; };
XMLHttpRequest.prototype.getAllResponseHeaders=function(){ return ''; };
XMLHttpRequest.prototype.addEventListener=function(t,f){ (this._l[t]=this._l[t]||[]).push(f); };
XMLHttpRequest.prototype.abort=function(){};
XMLHttpRequest.prototype.send=function(b){ var x=this; function go(){
    var r=__request(x._m, x._u, b==null?'':String(b), __hdrs(x._h)); x.status=r[0]; x.responseText=r[1]; x.readyState=4;
    x.response = x.responseType==='json' ? (function(){ try{ return JSON.parse(r[1]); }catch(e){ return null; } })() : r[1];
    var ev={type:x.status?'load':'error', target:x};
    if(x.onreadystatechange) try{ x.onreadystatechange(ev); }catch(e){ console.log('xhr handler', e); }
    var h = x.status ? x.onload : x.onerror; if(h) try{ h.call(x, ev); }catch(e){ console.log('xhr handler', e); }
    (x._l[ev.type]||[]).forEach(function(f){ try{ f.call(x, ev); }catch(e){} }); (x._l['loadend']||[]).forEach(function(f){ try{ f.call(x, ev); }catch(e){} }); }
  if(this._async) setTimeout(go, 0); else go(); };
var navigator = { userAgent:'Mozilla/5.0 (PlayStation 5) ppweb/1', language:'en-US', languages:['en-US'], onLine:true };
var localStorage = (function(){ var m={}; return { getItem:function(k){ return k in m ? m[k] : null; }, setItem:function(k,v){ m[k]=String(v); }, removeItem:function(k){ delete m[k]; }, clear:function(){ m={}; } }; })();
var sessionStorage = localStorage;
var innerWidth = 1280, innerHeight = 1024;
function getComputedStyle(){ return { getPropertyValue:function(){ return ''; } }; }
function matchMedia(q){ return { matches:false, media:q, addListener:function(){}, addEventListener:function(){} }; }
)JS";
void def(JSValue g, const char *name, JSCFunction *fn, int n) { JS_SetPropertyStr(g_ctx, g, name, JS_NewCFunction(g_ctx, fn, name, n)); }
}

extern "C" {
void ppweb_dom_init(void) {
    if (g_rt) return;
    g_rt = JS_NewRuntime();
    g_ctx = JS_NewContext(g_rt);
    JS_NewClassID(g_rt, &g_el_class);
    JSClassDef cd; std::memset(&cd, 0, sizeof cd); cd.class_name = "Element";
    JS_NewClass(g_rt, g_el_class, &cd);
    JSValue proto = JS_NewObject(g_ctx);
    JS_SetClassProto(g_ctx, g_el_class, JS_DupValue(g_ctx, proto));
    JSValue g = JS_GetGlobalObject(g_ctx);
    JS_SetPropertyStr(g_ctx, g, "__proto", proto);
    def(g, "__key", n_key, 1); def(g, "__text", n_text, 1); def(g, "__set_html", n_set_html, 3);
    def(g, "__getattr", n_getattr, 2); def(g, "__setattr", n_setattr, 3); def(g, "__tag", n_tag, 1);
    def(g, "__parent", n_parent, 1); def(g, "__children", n_children, 1); def(g, "__query", n_query, 3); def(g, "__root", n_root, 0);
    def(g, "__log", n_log, 1); def(g, "__set_timeout", n_set_timeout, 2); def(g, "__set_interval", n_set_interval, 2);
    def(g, "__clear_timer", n_clear_timer, 1); def(g, "__fetch_sync", n_fetch_sync, 1);
    def(g, "__cookie_get", n_cookie_get, 0); def(g, "__cookie_set", n_cookie_set, 1); def(g, "__request", n_request, 4); def(g, "__media_play", n_media_play, 1);
    JS_FreeValue(g_ctx, g);
    JSValue r = JS_Eval(g_ctx, kPrelude, std::strlen(kPrelude), "<dom>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(r)) log_exception("prelude");
    JS_FreeValue(g_ctx, r);
}
void ppweb_dom_set_fetch(dom_fetch_fn fn) { g_dom_fetch = fn; }
void ppweb_dom_set_cookie_fns(dom_cookie_get_fn g, dom_cookie_set_fn s) { g_ck_get = g; g_ck_set = s; }
void ppweb_dom_set_location(const char *url) {
    if (!g_ctx) ppweb_dom_init();
    g_location = url ? url : "";
    JSValue g = JS_GetGlobalObject(g_ctx);
    JSValue loc = JS_NewObject(g_ctx);
    JS_SetPropertyStr(g_ctx, loc, "href", JS_NewString(g_ctx, g_location.c_str()));
    std::size_t p = g_location.find("://");
    std::size_t sl = p == std::string::npos ? std::string::npos : g_location.find('/', p + 3);
    JS_SetPropertyStr(g_ctx, loc, "origin", JS_NewString(g_ctx, (sl == std::string::npos ? g_location : g_location.substr(0, sl)).c_str()));
    JS_SetPropertyStr(g_ctx, loc, "hostname", JS_NewString(g_ctx, p == std::string::npos ? "" : g_location.substr(p + 3, (sl == std::string::npos ? g_location.size() : sl) - p - 3).c_str()));
    JS_SetPropertyStr(g_ctx, loc, "pathname", JS_NewString(g_ctx, sl == std::string::npos ? "/" : g_location.substr(sl).c_str()));
    JS_SetPropertyStr(g_ctx, g, "location", loc);
    JS_FreeValue(g_ctx, g);
    for (auto &t : g_timers) JS_FreeValue(g_ctx, t.fn);   // a new page: the old page's timers and listeners go
    g_timers.clear();
    const char *reset = "__L = {}; document.readyState='loading';";
    JSValue r = JS_Eval(g_ctx, reset, std::strlen(reset), "<reset>", JS_EVAL_TYPE_GLOBAL);
    JS_FreeValue(g_ctx, r);
}
static int call_bool(const char *src) {
    JSValue r = JS_Eval(g_ctx, src, std::strlen(src), "<call>", JS_EVAL_TYPE_GLOBAL);
    int b = 0;
    if (JS_IsException(r)) log_exception("event"); else b = JS_ToBool(g_ctx, r);
    JS_FreeValue(g_ctx, r);
    run_jobs();
    return b;
}
// run the page scripts, then DOMContentLoaded + load; 1 if the DOM changed
int ppweb_dom_run(const char *const *scripts, int n) {
    if (!g_ctx) ppweb_dom_init();
    g_els.clear(); g_log.clear(); g_dirty = false;
    for (int i = 0; i < n; i++) {
        if (!scripts[i] || !scripts[i][0]) continue;
        JSValue r = eval_cached(scripts[i]);   // Fase 7: bytecode cache for big scripts
        if (JS_IsException(r)) log_exception("script");
        JS_FreeValue(g_ctx, r);
        run_jobs();
    }
    call_bool("document.readyState='interactive'; __fire('DOMContentLoaded'); document.readyState='complete'; __fire('load'); false");
    JS_RunGC(g_rt);
    return g_dirty ? 1 : 0;
}
// a click on this element: 'click' bubbles up; returns bit0 = default prevented (do not follow the link), bit1 = DOM changed
int ppweb_dom_click(void *element) {
    if (!g_ctx || !element) return 0;
    auto doc = ppweb::dom_document();
    if (!doc) return 0;
    litehtml::element::ptr target;
    // find the shared_ptr for the raw pointer by walking up from the root
    std::vector<litehtml::element::ptr> st{doc->root()};
    while (!st.empty() && !target) { auto e = st.back(); st.pop_back(); if (!e) continue; if (e.get() == element) { target = e; break; } for (auto &c : e->children()) st.push_back(c); }
    if (!target) return 0;
    g_dirty = false;
    JSValue g = JS_GetGlobalObject(g_ctx);
    JSValue chain = JS_NewArray(g_ctx);
    uint32_t i = 0;
    for (auto e = target; e; e = e->parent()) JS_SetPropertyUint32(g_ctx, chain, i++, wrap_el(e));
    JS_SetPropertyStr(g_ctx, g, "__chain", chain);
    JS_FreeValue(g_ctx, g);
    const int prevented = call_bool("__dispatch(__chain, 'click')");
    return (prevented ? 1 : 0) | (g_dirty ? 2 : 0);
}
void ppweb_dom_set_request(dom_req_fn fn) { g_req = fn; }
// Fase 6: an event of this type on this element (or the document when element is null); key for keyboard events.
// Returns bit0 = default prevented, bit1 = DOM changed
int ppweb_dom_event(void *element, const char *type, const char *key) {
    if (!g_ctx || !type) return 0;
    auto doc = ppweb::dom_document();
    if (!doc) return 0;
    litehtml::element::ptr target;
    if (element) {
        std::vector<litehtml::element::ptr> st{doc->root()};
        while (!st.empty() && !target) { auto e = st.back(); st.pop_back(); if (!e) continue; if (e.get() == element) { target = e; break; } for (auto &c : e->children()) st.push_back(c); }
    }
    g_dirty = false;
    JSValue g = JS_GetGlobalObject(g_ctx);
    JSValue chain = JS_NewArray(g_ctx);
    uint32_t i = 0;
    for (auto e = target; e; e = e->parent()) JS_SetPropertyUint32(g_ctx, chain, i++, wrap_el(e));
    JS_SetPropertyStr(g_ctx, g, "__chain", chain);
    JS_SetPropertyStr(g_ctx, g, "__etype", JS_NewString(g_ctx, type));
    JS_SetPropertyStr(g_ctx, g, "__ekey", JS_NewString(g_ctx, key ? key : ""));
    JS_FreeValue(g_ctx, g);
    const int prevented = call_bool("__chain.length ? __dispatch(__chain, __etype, __ekey) : __dispatch([], __etype, __ekey)");
    return (prevented ? 1 : 0) | (g_dirty ? 2 : 0);
}
int ppweb_dom_tick(double now_ms) {
    if (!g_ctx) return 0;
    g_now_ms = now_ms;
    g_dirty = false;
    for (int guard = 0; guard < 64; guard++) {
        int k = -1;
        for (int i = 0; i < (int)g_timers.size(); i++) if (g_timers[i].due <= now_ms && (k < 0 || g_timers[i].due < g_timers[k].due)) k = i;
        if (k < 0) break;
        Timer t = g_timers[k];
        if (t.every > 0) g_timers[k].due = now_ms + t.every; else g_timers.erase(g_timers.begin() + k);
        JSValue r = JS_Call(g_ctx, t.fn, JS_UNDEFINED, 0, nullptr);
        if (JS_IsException(r)) log_exception("timer");
        JS_FreeValue(g_ctx, r);
        if (t.every <= 0) JS_FreeValue(g_ctx, t.fn);
    }
    run_jobs();
    return g_dirty ? 1 : 0;
}
int ppweb_dom_has_timers(void) { return g_timers.empty() ? 0 : 1; }
int ppweb_dom_log(char *out, int cap) {
    std::string all;
    for (auto &l : g_log) { all += l; all += '\n'; }
    std::snprintf(out, cap, "%s", all.c_str());
    return (int)g_log.size();
}
}
