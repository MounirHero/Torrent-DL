// PS Play Native GL - Sistema di log diagnostico (v7.8).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Obiettivo: poter ricostruire OGNI problema sul campo senza indovinare.
//
//   logs/YYYYMMDD.log      log principale della giornata (tutti i tag)
//   logs/errors.log        solo W/E/F, da leggere per primo
//   logs/tags/<tag>.log    un file per area (iptv, torrent, ui, net, ...), come l'ELF
//   logs/crash.log         storico crash (append)
//   logs/crash_last.log    ultimo crash completo: segnale, registri, backtrace,
//                          ultimi 64 breadcrumb, ultime 80 righe di log, contesto
//
// Ogni riga: HH:MM:SS.mmm +uptime L [thread] [tag] func:line  messaggio
//
// Uso:
//   PPL_I("iptv", "playlist %s: %d canali", name, n);
//   PPL_E("net", "GET %s fallita: %s", url, err);
//   PPL_SCOPE("shop", "load_catalogs");          // durata, W se > 150 ms sul main
//   psplay::log::crumb("open_page:iptv");         // marcatore anti-crash
//   psplay::log::set_ctx(psplay::log::Ctx::media, path);
//
// Thread-safe. Prima di set_root() le righe restano in RAM e vengono scritte
// su file appena la cartella dati e' nota (il jailbreak avviene prima).
#pragma once

#include <cstdarg>
#include <cstddef>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace psplay::log
{

enum class Level : std::uint8_t
{
    trace = 0,
    debug,
    info,
    warn,
    error,
    fatal,
    off,
};

enum class Ctx : std::uint8_t
{
    page = 0, // pagina UI corrente
    media,    // file/URL in riproduzione
    net,      // ultima richiesta di rete
    action,   // ultima azione utente (tasto + pagina)
    count,
};

struct Entry
{
    std::uint64_t seq = 0;
    std::uint64_t uptime_ms = 0;
    std::int64_t wall_ms = 0;
    Level level = Level::info;
    char tag[16] {};
    char thread[16] {};
    char text[224] {};
};

struct Counters
{
    std::uint64_t lines = 0;
    std::uint64_t warnings = 0;
    std::uint64_t errors = 0;
    std::uint64_t workers_started = 0;
    std::uint64_t workers_failed = 0;
    int workers_active = 0;
    std::uint64_t stalls = 0;
    std::uint64_t slow_frames = 0;
    int markers = 0;
};

// ---- ciclo di vita ----
void init(const char *app_version);          // primissima riga del costruttore
const char *app_version();                   // v8.10: the string given to init()
void set_root(const std::string &data_root); // root dati nota/cambiata: scarica il backlog
void install_crash_handler();                // SIGSEGV/BUS/ILL/FPE/ABRT -> crash_last.log
void symbolize_last_crash(const char *symfile); // v8.10: function names into crash_last.log
void start_watchdog(int stall_ms = 2500);    // rileva main thread bloccato
void shutdown();

// ---- livelli ----
void set_file_level(Level level); // default: debug (persistito in logs/level.txt)
Level file_level();
bool enabled(Level level);
const char *level_name(Level level);
char level_char(Level level);
Level parse_level(const char *text); // "T","debug","W",... (default info)

// ---- scrittura ----
void set_verbose(bool on);   // b100: the debug lines on / off
void writef(Level level, const char *tag, const char *func, const char *file, int line,
            const char *fmt, ...) __attribute__((format(printf, 6, 7)));
void write(Level level, const char *tag, const char *func, const char *file, int line,
           const std::string &msg);
void vwritef(Level level, const char *tag, const char *func, const char *file, int line,
             const char *fmt, va_list ap);
void hexdump(Level level, const char *tag, const char *label, const void *data,
             std::size_t size, std::size_t max_bytes = 256);

// ---- diagnostica ----
void crumb(const char *s);                 // breadcrumb (ring 256)
void write_crash_summary();                // v8.31: logs/crash_summary.txt from every crash
// ---- v8.30: flight recorder (names must be string literals) ----
void trace_enter(const char *name);
void trace_leave(const char *name);
void trace_mark(const char *name);
void trace_frame_report(unsigned frame_ms); // logs the last frame's events when it was slow
#define PP_TRACE_CAT2(a, b) a##b
#define PP_TRACE_CAT(a, b) PP_TRACE_CAT2(a, b)
#define PP_TRACE(name) ::psplay::log::TraceScope PP_TRACE_CAT(pp_trace_, __LINE__)(name)
struct TraceScope
{
    const char *n;
    explicit TraceScope(const char *name) : n(name) { trace_enter(name); }
    ~TraceScope() { trace_leave(n); }
    TraceScope(const TraceScope &) = delete;
    TraceScope &operator=(const TraceScope &) = delete;
};
void set_ctx(Ctx slot, const char *value); // contesto stampato nei crash
void set_ctx(Ctx slot, const std::string &value);
int marker(const char *why); // "=== MARKER #n ===": premere quando si vede il bug
void heartbeat();
// v9.13: time spent in the main thread's update (0) and draw (1) since the last heartbeat, for the slow-frame warning
void phase_add(int which, unsigned long long us);
struct PhaseScope
{
    int which;
    std::chrono::steady_clock::time_point t0;
    explicit PhaseScope(int w) : which(w), t0(std::chrono::steady_clock::now()) {}
    ~PhaseScope()
    {
        phase_add(which, static_cast<unsigned long long>(
                             std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count()));
    }
    PhaseScope(const PhaseScope &) = delete;
    PhaseScope &operator=(const PhaseScope &) = delete;
};            // main thread, una volta per frame
void thread_enter(const char *name);
void thread_exit();
const char *thread_name();
void note_worker_failed(const char *name);
Counters counters();

// ---- lettura (viewer in-app e WebPanel) ----
std::uint64_t last_seq();
std::size_t recent(std::vector<Entry> &out, std::size_t max, Level min_level = Level::trace,
                   std::uint64_t since_seq = 0, const char *tag = nullptr);
std::string json_since(std::uint64_t since_seq, std::size_t max, Level min_level,
                       const char *tag);
std::string files_json();               // elenco file in logs/
std::string read_file(const char *name, std::size_t max_bytes = 4u << 20); // nome sicuro
std::string dir();                      // <root>/logs
void clear_all();

// Durata di un blocco. Sul main thread oltre warn_ms produce un warning
// (un frame a 60 Hz dura 16 ms: oltre 150 ms l'utente vede lo scatto).
class Scope
{
  public:
    Scope(const char *tag, const char *name, const char *file, int line, int warn_ms = 150);
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

  private:
    const char *tag_;
    const char *name_;
    const char *file_;
    int line_;
    int warn_ms_;
    std::uint64_t t0_;
};

std::uint64_t now_ms(); // monotono
// v10.02: secrets are masked in every log line (see scrub in plog.cpp)
void add_secret(const std::string &value); // a value typed in a password / key field
void rescan_secrets();                     // after saving keys or accounts
std::string scrub(const std::string &line);

} // namespace psplay::log

#define PPL(lvl, tag, ...)                                                                 \
    do                                                                                     \
    {                                                                                      \
        if (::psplay::log::enabled(lvl))                                                   \
            ::psplay::log::writef(lvl, tag, __func__, __FILE__, __LINE__, __VA_ARGS__);    \
    } while (0)

#define PPL_T(tag, ...) PPL(::psplay::log::Level::trace, tag, __VA_ARGS__)
#define PPL_D(tag, ...) PPL(::psplay::log::Level::debug, tag, __VA_ARGS__)
#define PPL_I(tag, ...) PPL(::psplay::log::Level::info, tag, __VA_ARGS__)
#define PPL_W(tag, ...) PPL(::psplay::log::Level::warn, tag, __VA_ARGS__)
#define PPL_E(tag, ...) PPL(::psplay::log::Level::error, tag, __VA_ARGS__)
#define PPL_F(tag, ...) PPL(::psplay::log::Level::fatal, tag, __VA_ARGS__)

#define PPL_CAT2(a, b) a##b
#define PPL_CAT(a, b) PPL_CAT2(a, b)
#define PPL_SCOPE(tag, name)                                                               \
    ::psplay::log::Scope PPL_CAT(ppl_scope_, __LINE__)(tag, name, __FILE__, __LINE__)
