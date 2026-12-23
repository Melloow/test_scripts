// Script engine: no game dependency, so it can be tested on its own.
#pragma once
#include <string>
#include <vector>
#include <list>
#include <functional>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <algorithm>
namespace ts {
using std::string;
enum Op { EXEC, WAIT, CALL, START, REPEAT, EXITS };
struct Cmd { Op op; string text; double ms; int line; };
struct Script { int id; string name; std::vector<Cmd> c; size_t pc = 0; double t = 0; bool paused = false, dead = false; int waitFor = 0; int loops = 0, left = -2, sent = 0; double pausedAt = 0; };

inline string low(string s) { for (auto &c : s) c = (char)tolower((unsigned char)c); return s; }
inline string trim(const string &s) { size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n"); return a == string::npos ? "" : s.substr(a, b - a + 1); }
inline string unq(string s) { s = trim(s); if (s.size() > 1 && s[0] == '"' && s.back() == '"') s = trim(s.substr(1, s.size() - 2)); return s; }
inline bool isnum(const string &s) { bool d = false; for (char c : s) { if (isdigit((unsigned char)c)) d = true; else if (c != '.' && c != ',') return false; } return d; }

struct Engine {
	std::function<void(const string &)> exec;            // send one console command
	std::function<void(const string &)> print;           // console message
	std::function<bool(const string &, string &, string &)> load; // name -> text, clean name
	std::list<Script> run; int nextId = 1; double budget = 1200, last = -1, rate = 900;

	void parse(const string &src, std::vector<Cmd> &out, const string &who) {
		size_t i = 0; int line = 0;
		if (src.compare(0, 3, "\xEF\xBB\xBF") == 0) i = 3;
		while (i < src.size()) {
			size_t e = src.find('\n', i); if (e == string::npos) e = src.size();
			string l = src.substr(i, e - i); i = e + 1; line++;
			string cur; bool q = false; std::vector<string> parts;
			for (size_t k = 0; k < l.size(); k++) {
				if (l[k] == '"') q = !q;
				if (!q && l[k] == '/' && k + 1 < l.size() && l[k + 1] == '/') break;
				if (!q && l[k] == ';') { parts.push_back(cur); cur.clear(); continue; }
				if (l[k] != '\r') cur += l[k];
			}
			if (q) { cur = trim(cur) + '"'; print(who + " line " + std::to_string(line) + ": missing quote, added at the end."); }
			parts.push_back(cur);
			for (auto &p : parts) { string c = trim(p); if (!c.empty()) add(c, line, out, who); }
		}
	}
	void add(const string &c, int line, std::vector<Cmd> &out, const string &who) {
		size_t s = c.find_first_of(" \t"); string k = low(c.substr(0, s)), a = s == string::npos ? "" : unq(c.substr(s));
		if (k.size() > 1 && k[0] == '"' && k.back() == '"') k = k.substr(1, k.size() - 2);
		if (k == "wait" || k == "test_wait" || k == "script_wait") {
			double ms = 15; // "wait" alone = about one frame
			if (!a.empty()) {
				if (!isnum(a)) { print(who + " line " + std::to_string(line) + ": bad wait \"" + a + "\", ignored."); return; }
				std::replace(a.begin(), a.end(), ',', '.'); double v = atof(a.c_str());
				// "1.5" = seconds, "800" = milliseconds, small whole numbers = seconds
				ms = a.find('.') != string::npos || v <= 30 ? v * 1000 : v;
			}
			out.push_back({WAIT, "", ms, line});
		}
		else if ((k == "script_call" || k == "call") && !a.empty()) out.push_back({CALL, a, 0, line});
		else if ((k == "script_start" || k == "script_run" || k == "test_startscript" || k == "xexec") && !a.empty()) out.push_back({START, a, 0, line});
		else if (k == "script_repeat" || k == "repeat") out.push_back({REPEAT, "", isnum(a) ? atof(a.c_str()) : 0, line});
		else if (k == "script_exit") out.push_back({EXITS, "", 0, line});
		else {
			if (c.size() > 500) { print(who + " line " + std::to_string(line) + ": command too long (" + std::to_string(c.size()) + "), skipped."); return; }
			out.push_back({EXEC, c, 0, line});
		}
	}
	int start(const string &name, double now) {
		int alive = 0; for (auto &s : run) alive += !s.dead;
		if (alive >= 32) { print("Too many running scripts (32)."); return 0; }
		string text, clean; if (!load(name, text, clean)) return 0;
		Script s; s.id = nextId++; s.name = clean; s.t = now; parse(text, s.c, clean);
		if (s.c.empty()) { print(clean + ": nothing to run."); return 0; }
		run.push_back(s); return s.id;
	}
	static bool local(const string &c) { // commands that never leave the client
		string k = low(c.substr(0, c.find_first_of(" \t"))); static const char *L[] = {"alias", "bind", "unbind", "echo", "exec", "fps_max", "play", "playvol", "script_stop", "script_pause", "script_resume"};
		for (auto x : L) if (k == x) return true;
		return !k.empty() && (k[0] == '+' || k[0] == '-' || k.compare(0, 3, "cl_") == 0 || k.compare(0, 4, "con_") == 0);
	}
	void tick(double now) {
		if (last < 0) last = now;
		budget = std::min(1200.0, budget + (now - last) * rate / 1000); last = now;
		for (auto it = run.begin(); it != run.end(); ++it) step(*it, now);
		run.remove_if([](const Script &s) { return s.dead; });
	}
	void step(Script &s, double now) {
		if (s.dead || s.paused) return;
		if (s.waitFor) { for (auto &o : run) if (o.id == s.waitFor && !o.dead) return; s.waitFor = 0; s.t = now; }
		int guard = 0;
		while (s.t <= now) {
			if (++guard > 400) { s.t = now + 15; return; }
			if (s.pc >= s.c.size()) { s.dead = true; print("Script \"" + s.name + "\" finished."); return; }
			Cmd &c = s.c[s.pc];
			switch (c.op) {
			case WAIT: s.t += c.ms; s.pc++; break;
			case EXEC: {
				double n = local(c.text) ? 0 : c.text.size() + 2.0;
				if (n > budget && budget < 1200) { s.t = now; return; } // too fast for the server: hold and shift
				budget -= n; s.sent++; s.pc++; exec(c.text); break; }
			case START: s.pc++; start(c.text, now); break;
			case CALL: s.pc++; s.waitFor = start(c.text, now); if (s.waitFor) return; break;
			case REPEAT:
				if (c.ms > 0) { if (s.left == -2) s.left = (int)c.ms; if (s.left-- <= 0) { s.left = -2; s.pc++; break; } }
				s.loops++; s.pc = 0; { double w = 0; for (auto &x : s.c) if (x.op == WAIT) w += x.ms; bool call = false; for (auto &x : s.c) call |= x.op == CALL;
				if (w < 50 && !call) { if (s.loops == 1) print("Script \"" + s.name + "\" loops without wait: slowed down to protect the game."); s.t = std::max(s.t, now) + 100; } } break;
			case EXITS: s.dead = true; print("Script \"" + s.name + "\" finished."); return;
			}
		}
	}
	// target: all, an id, or a name
	std::vector<Script *> find(const string &w) { std::vector<Script *> r; string k = low(w); for (auto &s : run) if (!s.dead && (k == "all" || k == std::to_string(s.id) || k == low(s.name) || k == low(s.name.substr(0, s.name.rfind('.'))))) r.push_back(&s); return r; }
	void stop(const string &w) { auto v = find(w); for (auto s : v) { s->dead = true; print("Stopped \"" + s->name + "\"."); } if (v.empty()) print("No running script matches \"" + w + "\"."); }
	void pause(const string &w, int mode, double now) { // 1 pause, 0 resume, 2 toggle
		auto v = find(w); if (v.empty()) print("No running script matches \"" + w + "\".");
		for (auto s : v) { bool p = mode == 2 ? !s->paused : mode == 1; if (p == s->paused) continue;
			if (p) s->pausedAt = now; else s->t += now - s->pausedAt; s->paused = p; print((p ? "Paused \"" : "Resumed \"") + s->name + "\"."); } }
	void list(double now) { if (run.empty()) print("No script running."); for (auto &s : run) if (!s.dead) print("  [" + std::to_string(s.id) + "] " + s.name + (s.paused ? "  PAUSED" : s.waitFor ? "  waiting for a called script" : "") + "  step " + std::to_string(s.pc) + "/" + std::to_string(s.c.size()) + ", " + std::to_string(s.sent) + " commands sent, loop " + std::to_string(s.loops)); }
	void clear() { run.clear(); }
};
}
