// Timer, stopwatch, focus timer and alarm.
#include "tools.h"
#include <mmsystem.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
using std::min; using std::max;

int g_ringing;
static const int64_t SEC = 1000, MIN = 60 * SEC, HOUR = 60 * MIN, MOST = 100 * HOUR - SEC;

// ================================================================ time
static int64_t wallMs() {  // UTC, milliseconds since 1970
    FILETIME f;
    GetSystemTimeAsFileTime(&f);
    return (int64_t)((((uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime) - 116444736000000000ULL) / 10000);
}
static int64_t steadyMs() {  // keeps counting during sleep and does not jump when the PC's time is changed
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return c.QuadPart / f.QuadPart * 1000 + c.QuadPart % f.QuadPart * 1000 / f.QuadPart;
}
static int64_t offset() { static const int64_t o = wallMs() - steadyMs(); return o; }
static int64_t nowMs() { return offset() + steadyMs(); }  // comparable with the times saved by an earlier run

static wstr at(int64_t utc, bool h24) {
    uint64_t t = (uint64_t)utc * 10000 + 116444736000000000ULL;
    FILETIME f = { (DWORD)t, (DWORD)(t >> 32) };
    SYSTEMTIME u, s;
    FileTimeToSystemTime(&f, &u); SystemTimeToTzSpecificLocalTime(0, &u, &s);
    wchar_t b[32];
    if (h24) swprintf(b, 32, L"%02d:%02d", s.wHour, s.wMinute);
    else swprintf(b, 32, L"%d:%02d %ls", s.wHour % 12 ? s.wHour % 12 : 12, s.wMinute, s.wHour < 12 ? L"AM" : L"PM");
    return b;
}
static wstr clockText(int minutes, bool h24) {
    wchar_t b[32];
    int h = minutes / 60, m = minutes % 60;
    if (h24) swprintf(b, 32, L"%02d:%02d", h, m); else swprintf(b, 32, L"%02d:%02d %ls", h % 12 ? h % 12 : 12, m, h < 12 ? L"AM" : L"PM");
    return b;
}
static wstr seconds(int64_t s) {
    wchar_t b[32];
    if (s >= 3600) swprintf(b, 32, L"%d:%02d:%02d", (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60)); else swprintf(b, 32, L"%02d:%02d", (int)(s / 60), (int)(s % 60));
    return b;
}
static wstr countdown(int64_t ms) { return seconds((ms + SEC - 1) / SEC); }  // rounded up, so 0 means it is really over
wstr toolHundredths(int64_t ms) { wchar_t b[8]; swprintf(b, 8, L".%02d", (int)(ms / 10 % 100)); return seconds(ms / SEC) + b; }

// ================================================================ state
struct Count {
    int64_t total, left, end;  // end = when it is over, 0 while it is not running
    bool on() const { return end != 0; }
    int64_t now() const { return end ? max<int64_t>(0, end - nowMs()) : left; }
    bool fresh() const { return !end && left == total; }
    void start() { if (!end && left > 0) end = nowMs() + left; }
    void pause() { left = now(); end = 0; }
    void set(int64_t t) { total = left = max(SEC, min(MOST, t)); end = 0; }
    void add(int64_t t) { int64_t n = min(MOST, now() + t); if (end) end = nowMs() + n; else left = n; }
};
static Count T = { 5 * MIN, 5 * MIN, 0 }, F = { 25 * MIN, 25 * MIN, 0 };
static int g_len[3] = { 25, 5, 15 }, g_phase, g_done;  // focus, break, long break; g_done = focus rounds finished in this set of 4
static int64_t g_acc, g_start;                          // stopwatch: time before the last start, moment of that start
static std::vector<int64_t> g_laps;
enum { ONCE, DAILY, WEEKDAYS };
static struct { int time = 7 * 60, on = 0, repeat = ONCE; int64_t at = 0, snooze = 0; } R;  // at and snooze are real clock times
static wstr g_typed;

static int64_t elapsed() { return g_acc + (g_start ? max<int64_t>(0, nowMs() - g_start) : 0); }

static int64_t nextAlarm() {
    SYSTEMTIME s;
    GetLocalTime(&s);
    s.wHour = s.wMinute = s.wSecond = s.wMilliseconds = 0;
    FILETIME f;
    SystemTimeToFileTime(&s, &f);
    uint64_t day = (uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime;
    for (int i = 0; i < 9; i++, day += 864000000000ULL) {
        FILETIME d = { (DWORD)day, (DWORD)(day >> 32) };
        SYSTEMTIME l, u;
        FileTimeToSystemTime(&d, &l);
        if (R.repeat == WEEKDAYS && (l.wDayOfWeek == 0 || l.wDayOfWeek == 6)) continue;
        l.wHour = (WORD)(R.time / 60); l.wMinute = (WORD)(R.time % 60);
        if (!TzSpecificLocalTimeToSystemTime(0, &l, &u) || !SystemTimeToFileTime(&u, &d)) continue;
        int64_t t = (int64_t)((((uint64_t)d.dwHighDateTime << 32 | d.dwLowDateTime) - 116444736000000000ULL) / 10000);
        if (t > wallMs()) return t;
    }
    return 0;
}
static void setAlarm(bool on) { R.on = on; R.snooze = 0; R.at = on ? nextAlarm() : 0; }

static void setPhase(int p) { g_phase = p; F.set(g_len[p] * MIN); }
static void nextPhase() {
    if (g_phase == 0) { g_done++; setPhase(g_done >= 4 ? 2 : 1); }
    else { if (g_phase == 2) g_done = 0; setPhase(0); }
}
void toolLengths(int focus, int rest, int longRest) {
    int n[3] = { focus, rest, longRest };
    bool fresh = F.fresh();
    for (int i = 0; i < 3; i++) g_len[i] = n[i];
    if (fresh) setPhase(g_phase);  // a round that has begun keeps its length
}

// ================================================================ what it says
void toolText(int v, bool h24, wstr& big, wstr& sub) {
    wchar_t b[96];
    if (v == V_TIMER) {
        big = countdown(T.now());
        sub = T.on() ? L"Ends at " + at(wallMs() + T.now(), h24) : T.left <= 0 ? L"Time's up!" : !T.fresh() ? L"Paused" : !g_typed.empty() ? L"Press Enter to start" : L"Pick a time, or type it with the number keys";
    } else if (v == V_STOPWATCH) {
        int64_t t = elapsed();
        swprintf(b, 96, L".%d", (int)(t / 100 % 10));
        big = seconds(t / SEC) + b;
        if (g_start && !g_laps.empty()) { int64_t l = t - g_laps.back(); swprintf(b, 96, L"Lap %d  \x2022  ", (int)g_laps.size() + 1); sub = b + seconds(l / SEC); }
        else sub = g_start ? L"Running" : t ? L"Paused at " + toolHundredths(t) : L"Press Start or the space bar";
    } else if (v == V_FOCUS) {
        big = countdown(F.now());
        if (g_ringing == V_FOCUS) { sub = g_phase ? L"Focus done! Time for a break" : L"Break over! Ready to focus?"; return; }
        if (g_phase) sub = g_phase == 1 ? L"Break" : L"Long break";
        else { swprintf(b, 96, L"Focus %d of 4", g_done + 1); sub = b; }
        if (F.on()) sub += L"  \x2022  ends at " + at(wallMs() + F.now(), h24);
        else if (!F.fresh()) sub += L"  \x2022  paused";
        else if (!g_phase) { swprintf(b, 96, L"  \x2022  then a %d min break", g_len[g_done == 3 ? 2 : 1]); sub += b; }
    } else {
        if (g_typed.empty()) big = clockText(R.time, h24);
        else { wstr d = g_typed; d.resize(4, L'_'); big = d.substr(0, 2) + L":" + d.substr(2); }
        if (!g_typed.empty()) sub = L"Type 4 digits, 24-hour time";
        else if (g_ringing == V_ALARM) sub = L"Wake up!";
        else if (R.snooze) sub = L"Snoozing, rings again at " + at(R.snooze, h24);
        else if (R.on) {
            int m = (int)((R.at - wallMs() + MIN - 1) / MIN), h = m / 60;
            if (h >= 24) swprintf(b, 96, L"Rings in %d d %d h", h / 24, h % 24);
            else if (h) swprintf(b, 96, L"Rings in %d h %d min", h, m % 60); else swprintf(b, 96, L"Rings in %d min", m);
            sub = b;
        } else sub = L"Alarm is off";
    }
}

wstr toolBrief(bool h24) {
    wstr o;
    auto add = [&](const wstr& s) { o += (o.empty() ? L"" : L"  \x2022  ") + s; };
    if (T.on()) add(L"Timer " + countdown(T.now()));
    if (g_start) add(L"Stopwatch " + seconds(elapsed() / SEC));
    if (F.on()) add((g_phase ? L"Break " : L"Focus ") + countdown(F.now()));
    if (R.on || R.snooze) add(L"Alarm " + (R.snooze ? at(R.snooze, h24) : clockText(R.time, h24)));
    return o;
}

bool toolOn(int v) { return v == V_TIMER ? T.on() : v == V_STOPWATCH ? g_start != 0 : v == V_FOCUS ? F.on() : v == V_ALARM && (R.on || R.snooze); }
bool toolCounting() { return toolOn(V_TIMER) || toolOn(V_FOCUS) || toolOn(V_ALARM); }
const std::vector<int64_t>& toolLaps() { return g_laps; }

void toolButtons(int v, std::vector<ToolBtn>& o) {
    o.clear();
    bool ring = g_ringing == v;
    if (v == V_TIMER) {
        bool over = !T.on() && T.left <= 0, fresh = T.fresh();
        if (fresh) o.push_back({ A_MINUS, 0, L"\x2212 1 min", T.total > MIN ? BL_PLAIN : BL_DISABLED, 0 });
        else o.push_back({ over ? A_STOP : A_RESET, 0, ring ? L"Stop" : L"Reset", ring ? BL_STOP : BL_PLAIN, 0 });
        o.push_back({ A_MAIN, 0, over ? L"Restart" : T.on() ? L"Pause" : fresh ? L"Start" : L"Resume", ring ? BL_PLAIN : BL_MAIN, 0 });
        o.push_back({ A_PLUS, 0, L"+ 1 min", BL_PLAIN, 0 });
        static const struct { int m; const wchar_t* t; } P[] = { { 1, L"1 min" }, { 5, L"5 min" }, { 10, L"10 min" }, { 15, L"15 min" }, { 30, L"30 min" }, { 60, L"1 hour" } };
        if (fresh) for (auto& p : P) o.push_back({ A_PRESET, p.m, p.t, T.total == p.m * MIN ? BL_ON : BL_PLAIN, 1 });
    } else if (v == V_STOPWATCH) {
        o.push_back({ A_MAIN, 0, g_start ? L"Pause" : g_acc ? L"Resume" : L"Start", BL_MAIN, 0 });
        if (g_start) o.push_back({ A_LAP, 0, L"Lap", g_laps.size() < 99 ? BL_PLAIN : BL_DISABLED, 0 });
        else o.push_back({ A_RESET, 0, L"Reset", g_acc ? BL_PLAIN : BL_DISABLED, 0 });
    } else if (v == V_FOCUS) {
        if (ring) o.push_back({ A_STOP, 0, L"Stop", BL_STOP, 0 });
        else o.push_back({ A_RESET, 0, L"Reset", F.fresh() && !g_phase && !g_done ? BL_DISABLED : BL_PLAIN, 0 });
        o.push_back({ A_MAIN, 0, F.on() ? L"Pause" : !F.fresh() ? L"Resume" : g_phase ? L"Start Break" : L"Start Focus", ring ? BL_PLAIN : BL_MAIN, 0 });
        o.push_back({ A_SKIP, 0, L"Skip", BL_PLAIN, 0 });
    } else if (ring) {
        o.push_back({ A_STOP, 0, L"Stop", BL_STOP, 0 });
        o.push_back({ A_SNOOZE, 0, L"Snooze 5 min", BL_PLAIN, 0 });
    } else {
        bool on = R.on || R.snooze;
        o.push_back({ A_MAIN, 0, on ? L"Turn Off" : L"Turn On", on ? BL_PLAIN : BL_MAIN, 0 });
        static const wchar_t* const N[] = { L"Once", L"Every Day", L"Weekdays" };
        for (int i = 0; i < 3; i++) o.push_back({ A_REPEAT, i, N[i], R.repeat == i ? BL_ON : BL_PLAIN, 0 });
        static const struct { int m; const wchar_t* t; } P[] = { { -60, L"\x2212 1 h" }, { -10, L"\x2212 10 min" }, { -1, L"\x2212 1 min" }, { 1, L"+ 1 min" }, { 10, L"+ 10 min" }, { 60, L"+ 1 h" } };
        for (auto& p : P) o.push_back({ A_SHIFT, p.m, p.t, BL_PLAIN, 1 });
    }
}

// ================================================================ what it does
static void commitTyped() {  // alarm: "7" or "07" is 07:00, "073" is 07:30
    if (g_typed.empty()) return;
    g_typed.resize(4, L'0');
    int n = _wtoi(g_typed.c_str());
    g_typed.clear();
    if (n / 100 > 23 || n % 100 > 59) return;
    R.time = n / 100 * 60 + n % 100;
    if (R.on) setAlarm(true);
}
void toolLeave() { g_typed.clear(); }

void toolAct(int v, int a, int arg) {
    g_ringing = 0;
    if (v == V_ALARM) commitTyped(); else g_typed.clear();
    if (v == V_TIMER) {
        if (a == A_MAIN) { if (T.on()) T.pause(); else { if (T.left <= 0) T.left = T.total; T.start(); } }
        else if (a == A_RESET || a == A_STOP) T.set(T.total);
        else if (a == A_MINUS && T.fresh()) T.set(max(MIN, T.total - MIN));
        else if (a == A_PLUS) { bool over = !T.on() && T.left <= 0; if (T.fresh()) T.set(T.total + MIN); else T.add(MIN); if (over) T.start(); }
        else if (a == A_PRESET) T.set(arg * MIN);
    } else if (v == V_STOPWATCH) {
        if (a == A_MAIN) { if (g_start) { g_acc = elapsed(); g_start = 0; } else g_start = nowMs(); }
        else if (a == A_LAP && g_start && g_laps.size() < 99) g_laps.push_back(elapsed());
        else if (a == A_RESET && !g_start) { g_acc = 0; g_laps.clear(); }
    } else if (v == V_FOCUS) {
        if (a == A_MAIN) { if (F.on()) F.pause(); else F.start(); }
        else if (a == A_SKIP) nextPhase();
        else if (a == A_RESET) { g_done = 0; setPhase(0); }
    } else if (v == V_ALARM) {
        if (a == A_MAIN) setAlarm(!R.on && !R.snooze);
        else if (a == A_REPEAT) { R.repeat = arg; if (R.on) setAlarm(true); }
        else if (a == A_SHIFT) { R.time = (R.time + arg + 1440) % 1440; if (R.on) setAlarm(true); }
        else if (a == A_SNOOZE) R.snooze = wallMs() + 5 * MIN;
    }
}

bool toolKey(int v, WPARAM k) {
    if (k == VK_SPACE || k == VK_RETURN) {
        if (v == V_ALARM && !g_typed.empty()) commitTyped(); else toolAct(v, g_ringing ? A_STOP : A_MAIN, 0);
        return true;
    }
    if (v == V_STOPWATCH && k == 'L') { toolAct(v, A_LAP, 0); return true; }
    if (k == 'R' && v != V_ALARM) { toolAct(v, A_RESET, 0); return true; }
    int d = k >= '0' && k <= '9' ? (int)k - '0' : k >= VK_NUMPAD0 && k <= VK_NUMPAD9 ? (int)k - VK_NUMPAD0 : k == VK_BACK ? -1 : -2;
    if (d == -2 || g_ringing || (v != V_ALARM && !(v == V_TIMER && T.fresh()))) return false;
    if (d < 0) { if (g_typed.empty()) return true; g_typed.pop_back(); }
    if (v == V_ALARM) {
        if (d > 2 && g_typed.empty()) g_typed = L"0";  // no hour starts with 3 to 9
        if (d >= 0) g_typed += (wchar_t)('0' + d);
        if (g_typed.size() >= 4) commitTyped();
    } else {  // fills up from the right: 130 is 1 minute 30 seconds
        if (d >= 0 && g_typed.size() < 6 && (d || !g_typed.empty())) g_typed += (wchar_t)('0' + d);
        int n = _wtoi(g_typed.c_str());
        if (n) T.set((n / 10000 * 3600LL + n / 100 % 100 * 60 + n % 100) * SEC);
    }
    return true;
}

UINT toolNext(int v) {
    int64_t n = 0;
    auto in = [&](int64_t ms) { if (!n || ms < n) n = ms; };
    auto down = [&](const Count& c) { if (c.on()) { int64_t m = c.now() % SEC; in(m ? m : SEC); } };
    if (v == V_TIMER || v == V_CLOCK) down(T);
    if (v == V_FOCUS || v == V_CLOCK) down(F);
    if (g_start && (v == V_STOPWATCH || v == V_CLOCK)) { int64_t s = v == V_CLOCK ? SEC : 100; in(s - elapsed() % s); }
    return (UINT)n;
}

UINT toolWait() {
    int64_t n = 0;
    auto in = [&](int64_t ms) { ms = max<int64_t>(1, ms); if (!n || ms < n) n = ms; };
    if (T.on()) in(T.now());
    if (F.on()) in(F.now());
    if (R.at) in(R.at - wallMs());
    if (R.snooze) in(R.snooze - wallMs());
    return (UINT)min<int64_t>(n, 30 * SEC);  // look again now and then: timers of Windows do not count during sleep
}

int toolDue() {
    if (T.on() && T.now() <= 0) { T.end = 0; T.left = 0; return V_TIMER; }
    if (F.on() && F.now() <= 0) { nextPhase(); return V_FOCUS; }
    int64_t w = wallMs(), was = R.snooze && R.snooze <= w ? R.snooze : R.at && R.at <= w ? R.at : 0;
    if (!was) return 0;
    if (was == R.snooze) R.snooze = 0;
    else if (R.repeat == ONCE) { R.on = 0; R.at = 0; }
    else R.at = nextAlarm();
    return w - was < 10 * MIN ? V_ALARM : -1;  // hours late, after sleep or while the app was closed: too late to ring
}

void toolClockChanged() { if (R.on && R.at > wallMs()) R.at = nextAlarm(); }

// ================================================================ sound
void toolSound(bool on, int volume, bool loop) {  // three soft bell notes, then a pause
    static std::vector<uint8_t> wav;
    auto play = SYS("winmm.dll", PlaySoundW);
    if (!play) return;
    if (!wav.empty()) play(0, 0, 0);
    if (!on || volume <= 0) return;
    const int rate = 22050, n = rate * 2;
    wav.assign(44 + n * 2, 0);
    auto u32 = [&](int at, uint32_t v) { memcpy(&wav[at], &v, 4); };
    auto u16 = [&](int at, uint16_t v) { memcpy(&wav[at], &v, 2); };
    memcpy(&wav[0], "RIFF", 4); u32(4, 36 + n * 2); memcpy(&wav[8], "WAVEfmt ", 8); u32(16, 16); u16(20, 1); u16(22, 1);
    u32(24, rate); u32(28, rate * 2); u16(32, 2); u16(34, 16); memcpy(&wav[36], "data", 4); u32(40, n * 2);
    static const float NOTE[] = { 783.99f, 987.77f, 1174.66f };
    for (int i = 0; i < n; i++) {
        float v = 0;
        for (int k = 0; k < 3; k++) {
            float t = (float)i / rate - k * .22f;
            if (t < 0) continue;
            float env = min(1.f, t / .006f) * expf(-t * 4.5f);
            v += env * (sinf(6.28318f * NOTE[k] * t) + .25f * sinf(6.28318f * NOTE[k] * 2 * t) * expf(-t * 4));
        }
        v *= min(1.f, (n - i) / (rate * .05f)) * .45f * volume / 100;
        u16(44 + i * 2, (uint16_t)(int16_t)(max(-1.f, min(1.f, v)) * 32767));
    }
    play((LPCWSTR)&wav[0], 0, SND_MEMORY | SND_ASYNC | SND_NODEFAULT | (loop ? SND_LOOP : 0));
}

// ================================================================ kept between runs
void toolsSave(std::string& o) {
    auto line = [&](const char* k, std::initializer_list<int64_t> v) { o += k; char c = '='; for (int64_t i : v) { o += c + std::to_string(i); c = ','; } o += "\r\n"; };
    line("timer", { T.total, T.left, T.end });
    line("focus", { g_phase, g_done, F.left, F.end });
    line("stopwatch", { g_acc, g_start });
    if (!g_laps.empty()) { o += "laps="; for (size_t i = 0; i < g_laps.size(); i++) o += (i ? "," : "") + std::to_string(g_laps[i]); o += "\r\n"; }
    line("alarm", { R.time, R.on, R.repeat, R.at, R.snooze });
}

void toolsLoad(const std::string& k, const std::string& s) {
    std::vector<int64_t> v;
    for (const char* p = s.c_str(); *p && v.size() < 99;) { char* e; v.push_back(strtoll(p, &e, 10)); if (e == p) return; p = *e == ',' ? e + 1 : e; if (*e && *e != ',') return; }
    int64_t now = nowMs();
    auto resume = [&](Count& c, int64_t left, int64_t end) {  // one that ended while the app was closed starts over
        if (end > now && end - now <= MOST) c.end = end;
        else if (!end && left > 0 && left <= MOST) c.left = left;
    };
    if (k == "timer" && v.size() == 3) { T.set(v[0]); resume(T, v[1], v[2]); }
    if (k == "focus" && v.size() == 4 && v[0] >= 0 && v[0] <= 2 && v[1] >= 0 && v[1] <= 4) { g_done = (int)v[1]; setPhase((int)v[0]); if (!g_phase && g_done > 3) g_done = 0; resume(F, v[2], v[3]); }
    if (k == "stopwatch" && v.size() == 2 && v[0] >= 0) { g_acc = v[0]; g_start = v[1] > 0 && v[1] <= now ? v[1] : 0; }
    if (k == "laps") { g_laps = v; }
    if (k == "alarm" && v.size() == 5 && v[0] >= 0 && v[0] < 1440 && v[2] >= 0 && v[2] <= 2) {
        R.time = (int)v[0]; R.repeat = (int)v[2]; R.on = v[1] == 1; R.snooze = max<int64_t>(0, v[4]);
        if (R.on) R.at = v[3] > 0 && v[3] <= wallMs() ? v[3] : nextAlarm();
    }
}
