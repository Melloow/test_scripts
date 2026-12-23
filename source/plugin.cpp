// Test Scripts: client-side script player for Half-Life 2: Deathmatch (64-bit, -insecure).
// No hook, no memory patch: only the public plugin interface of the Source engine and a Windows timer.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include "core.h"
using namespace ts;
typedef void *(*CreateInterfaceFn)(const char *, int *);
typedef void (*MsgFn)(const char *, ...);
struct Rgba { unsigned char r, g, b, a; };

static MsgFn g_msg; static void *g_cvar, *g_client; static HMODULE g_self; static UINT_PTR g_timer; static int g_dll; static bool g_inGame; static Engine g_e;
template <class R, class... A> static R vcall(void *o, int slot, A... a) { return ((R(*)(void *, A...))(*(void ***)o)[slot])(o, a...); }
static double now() { static LARGE_INTEGER f; LARGE_INTEGER c; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return c.QuadPart * 1000.0 / f.QuadPart; }
static void say(const string &s) { if (g_msg) g_msg("[Scripts] %s\n", s.c_str()); }
// ICvar::ConsoleColorPrintf: always visible (tier0's ConColorMsg only shows with "developer 1")
static void color(const Rgba &c, const string &s) { if (g_cvar) ((void (*)(void *, const Rgba &, const char *, ...))(*(void ***)g_cvar)[23])(g_cvar, c, "%s\n", s.c_str()); }
static bool inGame() { return g_client && vcall<bool>(g_client, 26); }        // IVEngineClient::IsInGame

static string folder() { char p[MAX_PATH]; DWORD n = GetModuleFileNameA(g_self, p, MAX_PATH); string s(p, n); for (int i = 0; i < 2; i++) { size_t k = s.find_last_of("\\/"); if (k == string::npos) return "testscripts\\"; s.resize(k); } return s + "\\testscripts\\"; }
static bool readFile(const string &p, string &out) {
	HANDLE h = CreateFileA(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr); if (h == INVALID_HANDLE_VALUE) return false;
	LARGE_INTEGER z; bool ok = GetFileSizeEx(h, &z) && z.QuadPart < 4 * 1024 * 1024; if (ok) { out.resize((size_t)z.QuadPart); DWORD r = 0; ok = ReadFile(h, out.data(), (DWORD)out.size(), &r, nullptr) && r == out.size(); } CloseHandle(h); return ok; }
static bool loadScript(const string &name, string &text, string &clean) {
	clean = unq(name); std::replace(clean.begin(), clean.end(), '/', '\\'); if (low(clean).compare(0, 12, "testscripts\\") == 0) clean = clean.substr(12);
	if (clean.empty() || clean.find("..") != string::npos || clean.find(':') != string::npos || clean[0] == '\\') { say("Bad script name."); return false; }
	for (const char *x : {"", ".cfg", ".txt"}) { string l = low(clean + x); if (l.size() < 5 || (l.compare(l.size() - 4, 4, ".cfg") && l.compare(l.size() - 4, 4, ".txt"))) continue; if (readFile(folder() + clean + x, text)) { clean += x; return true; } }
	say("File not found: testscripts\\" + clean + " (type script_files to see the list)"); return false; }
static int files(const string &sub, int depth) { int n = 0; WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA((folder() + sub + "*").c_str(), &d); if (h == INVALID_HANDLE_VALUE) return 0;
	do { string f = d.cFileName; if (f[0] == '.') continue; if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth < 3) n += files(sub + f + "\\", depth + 1); continue; } string l = low(f); if (l.size() > 4 && (!l.compare(l.size() - 4, 4, ".cfg") || !l.compare(l.size() - 4, 4, ".txt"))) { say("  " + sub + f); n++; } } while (FindNextFileA(h, &d)); FindClose(h); return n; }

// ---- console commands (same memory layout as the game's ConCommand, 64-bit)
struct CCommandView { int argc, argv0; char args[512], argvb[512]; const char *argv[64]; string rest() const { return argc > 1 && argv0 > 0 && argv0 < 512 ? unq(string(args + argv0)) : ""; } };
struct Con { void **vt; Con *next; bool reg; const char *name, *help; int flags; void (*cb)(const CCommandView &); void *comp; unsigned char bits; };
static_assert(offsetof(Con, reg) == 0x10 && offsetof(Con, name) == 0x18 && offsetof(Con, help) == 0x20 && offsetof(Con, flags) == 0x28 && offsetof(Con, cb) == 0x30 && offsetof(Con, bits) == 0x40, "layout");
static void *c_dtor(Con *c, unsigned) { return c; } static bool c_true(Con *) { return true; } static bool c_flag(Con *c, int f) { return (c->flags & f) != 0; } static void c_add(Con *c, int f) { c->flags |= f; }
static const char *c_name(Con *c) { return c->name; } static const char *c_help(Con *c) { return c->help; } static bool c_reg(Con *c) { return c->reg; } static int c_id(Con *) { return g_dll; }
static void c_create(Con *, const char *, const char *, int) {} static void c_init(Con *) {} static int c_sugg(Con *, const char *, void *) { return 0; } static bool c_no(Con *) { return false; } static void c_disp(Con *c, const CCommandView &a) { c->cb(a); }
static void *g_cvt[] = {(void *)c_dtor, (void *)c_true, (void *)c_flag, (void *)c_add, (void *)c_name, (void *)c_help, (void *)c_reg, (void *)c_id, (void *)c_create, (void *)c_init, (void *)c_sugg, (void *)c_no, (void *)c_disp};

static void f_start(const CCommandView &a) { string n = a.rest(); if (n.empty()) { say("Usage: script_start <name>   (files are in hl2mp\\testscripts)"); return; } if (!inGame()) { say("Join a game first."); return; } int id = g_e.start(n, now()); if (id) say("Started \"" + n + "\" [" + std::to_string(id) + "]."); }
static void f_stop(const CCommandView &a) { string n = a.rest(); g_e.stop(n.empty() ? "all" : n); }
static void f_pause(const CCommandView &a) { string n = a.rest(); g_e.pause(n.empty() ? "all" : n, 2, now()); }
static void f_resume(const CCommandView &a) { string n = a.rest(); g_e.pause(n.empty() ? "all" : n, 0, now()); }
static void f_list(const CCommandView &) { g_e.list(now()); }
static void f_files(const CCommandView &) { say("Scripts in " + folder()); if (!files("", 0)) say("  (empty) Put your .cfg files there."); }
static void f_speed(const CCommandView &a) { string n = a.rest(); double v = atof(n.c_str()); if (n.empty() || v < 0.2 || v > 5) say("Usage: script_speed <0.2 to 5>   now " + std::to_string(g_e.rate / 900).substr(0, 4) + ". Lower it if you get an overflow."); else { g_e.rate = 900 * v; say("Speed set to " + n + "."); } }
static void f_help(const CCommandView &) { for (const char *l : {"script_start <name>    run hl2mp\\testscripts\\<name>.cfg", "script_stop [name|id]  stop one script, or all", "script_pause [name|id] pause, type again to resume", "script_list            running scripts", "script_files           available scripts", "script_speed <0.2-5>   sending speed (1 = normal)", "Inside a script: wait 1.5 = 1.5 s, wait 800 = 800 ms, wait 2 = 2 s", "script_call <name>, script_start <name>, script_repeat [count], script_exit"}) say(l); }
#define C(n, h, f) {g_cvt, nullptr, false, n, h, 0, f, nullptr, 2}
static Con g_con[] = {C("script_start", "Run a script from hl2mp/testscripts", f_start), C("script_stop", "Stop a script (name, id or all)", f_stop), C("script_pause", "Pause or resume a script", f_pause), C("script_resume", "Resume a script", f_resume), C("script_list", "List running scripts", f_list), C("script_files", "List available scripts", f_files), C("script_speed", "Sending speed", f_speed), C("script_info", "Help for the script player", f_help),
	C("test_startscript", "Same as script_start", f_start), C("script_run", "Same as script_start", f_start), C("xExec", "Same as script_start", f_start), C("xStop", "Same as script_stop", f_stop)};

static void welcome() {
	const Rgba green = {80, 255, 80, 255}, white = {225, 225, 225, 255};
	color(green, "==================================================");
	color(green, "[Scripts] Test Scripts 1.1 loaded: everything is working!");
	color(green, "==================================================");
	for (const char *l : {"Put your .cfg files in hl2mp\\testscripts, join a game, then use:", "  script_start <name>   run a script          (example: script_start exemple)", "  script_stop  <name>   stop it               (no name = stop all)", "  script_pause <name>   pause / resume it", "  script_list           show running scripts", "  script_files          show available scripts", "  script_info           full help", "Waits inside a script: test_wait 1.5 = 1.5 seconds, test_wait 800 = 800 ms"}) color(white, l);
	color(green, "=================================================="); }
static void CALLBACK onTimer(HWND, UINT, UINT_PTR, DWORD) {
	// The plugin loads before the console exists: greet once the game's main loop has been running for a moment.
	static int ticks; static double first; if (ticks >= 0) { if (!ticks) first = now(); if (++ticks > 60 && now() - first > 2000) { ticks = -1; welcome(); } }
	static bool busy; if (busy) return; busy = true; bool g = inGame();
	if (g_inGame && !g && !g_e.run.empty()) { g_e.clear(); say("Left the game: scripts stopped."); }
	g_inGame = g; if (g) g_e.tick(now()); busy = false; }

// ---- IServerPluginCallbacks
static bool p_load(void *, CreateInterfaceFn eng, CreateInterfaceFn) {
	HMODULE t = GetModuleHandleA("tier0.dll"); g_msg = t ? (MsgFn)GetProcAddress(t, "Msg") : nullptr;
	if (!strstr(GetCommandLineA(), "-insecure")) { say("Not loaded: start the game with -insecure."); return false; }
	g_cvar = eng("VEngineCvar004", nullptr); g_client = eng("VEngineClient014", nullptr);
	auto from = [](const char *m, const char *i) -> void * { HMODULE h = GetModuleHandleA(m); auto f = h ? (CreateInterfaceFn)GetProcAddress(h, "CreateInterface") : nullptr; return f ? f(i, nullptr) : nullptr; };
	if (!g_cvar) g_cvar = from("vstdlib.dll", "VEngineCvar004"); if (!g_client) g_client = from("engine.dll", "VEngineClient014");
	if (!g_cvar || !g_client) { say("Not loaded: this game version is not supported."); g_cvar = g_client = nullptr; return false; }
	g_e.exec = [](const string &c) { string l = c + "\n"; vcall<void>(g_client, 106, l.c_str()); };   // ClientCmd_Unrestricted
	g_e.print = say; g_e.load = loadScript; CreateDirectoryA(folder().c_str(), nullptr);
	g_dll = vcall<int>(g_cvar, 5); for (auto &c : g_con) vcall<void>(g_cvar, 6, &c);
	g_timer = SetTimer(nullptr, 0, 10, onTimer); if (!g_timer) say("Warning: timer failed, scripts will not run.");
	return true; }
static void p_unload(void *) { if (g_timer) KillTimer(nullptr, g_timer); g_timer = 0; g_e.clear(); if (g_cvar) for (auto &c : g_con) if (c.reg) vcall<void>(g_cvar, 7, &c); g_cvar = g_client = nullptr; }
static void p_void(void *) {} static const char *p_desc(void *) { return "Test Scripts 1.1"; } static int p_cont(void *) { return 0; }
static void *g_pvt[] = {(void *)p_load, (void *)p_unload, (void *)p_void, (void *)p_void, (void *)p_desc, (void *)p_void, (void *)p_void, (void *)p_void, (void *)p_void, (void *)p_void, (void *)p_void, (void *)p_void, (void *)p_void, (void *)p_void, (void *)p_cont, (void *)p_cont, (void *)p_cont, (void *)p_void, (void *)p_void, (void *)p_void};
static struct { void **vt; } g_plugin = {g_pvt};
extern "C" __declspec(dllexport) void *CreateInterface(const char *n, int *r) { bool ok = n && !strcmp(n, "ISERVERPLUGINCALLBACKS003"); if (r) *r = ok ? 0 : 1; return ok ? &g_plugin : nullptr; }
BOOL WINAPI DllMain(HINSTANCE h, DWORD w, LPVOID) { if (w == DLL_PROCESS_ATTACH) { g_self = h; DisableThreadLibraryCalls(h); } return TRUE; }
