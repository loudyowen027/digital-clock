// Portable Desktop - window, settings, clock, tools, media player and notification cards.
#include "draw.h"
#include "tools.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <commdlg.h>
#include <math.h>
#include <stdio.h>
#include <algorithm>
using std::min; using std::max;

// ================================================================ helpers
FARPROC sysProc(const wchar_t* dll, const char* fn) {
    HMODULE m = GetModuleHandleW(dll);
    if (!m) m = LoadLibraryExW(dll, 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return m ? GetProcAddress(m, fn) : 0;
}
wstr utf16(const char* s, int n) {
    if (n < 0) n = (int)strlen(s);
    int k = MultiByteToWideChar(CP_UTF8, 0, s, n, 0, 0);
    wstr o(k, 0);
    MultiByteToWideChar(CP_UTF8, 0, s, n, &o[0], k);
    return o;
}
std::string utf8(const wstr& s) {
    int k = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), 0, 0, 0, 0);
    std::string o(k, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &o[0], k, 0, 0);
    return o;
}
static bool exists(const wstr& p) { return !p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static wstr env(const wchar_t* n) { wchar_t b[MAX_PATH] = L""; GetEnvironmentVariableW(n, b, MAX_PATH); return b; }
static std::string readFile(const wstr& p) {
    std::string s;
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return s;
    DWORD n = GetFileSize(h, 0), r = 0;
    if (n < 1 << 20) { s.resize(n); if (!ReadFile(h, &s[0], n, &r, 0)) r = 0; s.resize(r); }
    CloseHandle(h);
    return s;
}

// ================================================================ settings
enum { DARK, LIGHT, WALL, COVER };       // COVER = picture of the song that is playing
enum { MP_OFF, MP_AUTO, MP_ALWAYS };     // media player: never, only while the mouse moves, always
enum { VIS_OFF, VIS_BARS, VIS_WAVE };    // audio visualizer
struct Config {
    int theme = DARK; wstr wallpaper; int contain = 0, dim = 35, blur = 0;
    int base = DARK, coverDim = 40, coverBlur = 6;  // base = background used while COVER has nothing to show
    int media = MP_ALWAYS, mediaPos = 7, mediaSize = 130;  // size in percent
    int vis = VIS_BARS, visHeight = 30;  // height in percent of the window
    wstr font = L"Segoe UI"; int size = 136; uint32_t color = 0xFFFFFF; int pos = 4;
    int seconds = 0, h24 = 1, date = 1;
    int notif = 1, corner = 3, duration = 8, maxVisible = 3;
    int startFs = 0, autohide = 1, awake = 1;
    int volume = 70, focusMin = 25, breakMin = 5, longMin = 15;  // timer and alarm sound in percent; focus timer in minutes
};
static Config C;
static wstr g_dataDir;

struct IntKey { const char* k; int Config::*v; int lo, hi; };
static const IntKey INTS[] = {
    { "theme", &Config::theme, 0, 3 }, { "contain", &Config::contain, 0, 1 }, { "dim", &Config::dim, 0, 85 }, { "blur", &Config::blur, 0, 24 },
    { "size", &Config::size, 48, 240 }, { "position", &Config::pos, 0, 8 }, { "seconds", &Config::seconds, 0, 1 }, { "24h", &Config::h24, 0, 1 },
    { "date", &Config::date, 0, 1 }, { "notifications", &Config::notif, 0, 1 }, { "corner", &Config::corner, 0, 3 },
    { "duration", &Config::duration, 0, 3600 }, { "max_visible", &Config::maxVisible, 1, 5 }, { "start_fullscreen", &Config::startFs, 0, 1 },
    { "autohide", &Config::autohide, 0, 1 }, { "keep_awake", &Config::awake, 0, 1 },
    { "base_theme", &Config::base, 0, 2 }, { "cover_dim", &Config::coverDim, 0, 85 }, { "cover_blur", &Config::coverBlur, 0, 24 },
    { "media_player", &Config::media, 0, 2 }, { "media_position", &Config::mediaPos, 0, 8 }, { "media_size", &Config::mediaSize, 70, 300 },
    { "visualizer", &Config::vis, 0, 2 }, { "visualizer_height", &Config::visHeight, 10, 70 },
    { "alert_volume", &Config::volume, 0, 100 }, { "focus_minutes", &Config::focusMin, 5, 90 }, { "break_minutes", &Config::breakMin, 1, 30 }, { "long_break_minutes", &Config::longMin, 5, 60 },
};
static const char* const POS9[] = { "top-left", "top-center", "top-right", "center-left", "center", "center-right", "bottom-left", "bottom-center", "bottom-right" };
static const char* const POS4[] = { "top-left", "top-right", "bottom-left", "bottom-right" };

static void saveConfig() {
    std::string o;
    for (auto& i : INTS) o += std::string(i.k) + "=" + std::to_string(C.*i.v) + "\r\n";
    char c[16]; snprintf(c, 16, "%06X", (unsigned)C.color);
    o += "color=" + std::string(c) + "\r\nfont=" + utf8(C.font) + "\r\nwallpaper=" + utf8(C.wallpaper) + "\r\n";
    toolsSave(o);
    CreateDirectoryW(g_dataDir.c_str(), 0);
    wstr f = g_dataDir + L"\\config.ini", t = f + L".tmp";
    HANDLE h = CreateFileW(t.c_str(), GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    BOOL ok = WriteFile(h, o.data(), (DWORD)o.size(), &w, 0) && w == o.size();
    CloseHandle(h);
    if (ok) MoveFileExW(t.c_str(), f.c_str(), MOVEFILE_REPLACE_EXISTING); else DeleteFileW(t.c_str());
}

// Value of a key in the flat JSON written by the old Electron version.
static bool jsonGet(const std::string& j, const char* key, wstr& out) {
    size_t p = j.find("\"" + std::string(key) + "\"");
    if (p == std::string::npos || (p = j.find(':', p)) == std::string::npos) return false;
    p++;
    while (p < j.size() && strchr(" \t\r\n", j[p])) p++;
    if (p >= j.size()) return false;
    if (j[p] != '"') { size_t e = j.find_first_of(",}\r\n", p); out = utf16(j.substr(p, e - p).c_str()); return true; }
    std::string s;
    out.clear();
    for (p++; p < j.size() && j[p] != '"'; p++) {
        if (j[p] != '\\' || p + 1 >= j.size()) { s += j[p]; continue; }
        char c = j[++p];
        if (c == 'u' && p + 4 < j.size()) { out += utf16(s.c_str()); s.clear(); out += (wchar_t)strtol(j.substr(p + 1, 4).c_str(), 0, 16); p += 4; }
        else s += c == 'n' ? '\n' : c == 't' ? '\t' : c;
    }
    out += utf16(s.c_str());
    return true;
}

static bool copyWallpaper(const wstr& from) {
    size_t d = from.rfind(L'.'), sl = from.rfind(L'\\');
    wstr to = g_dataDir + L"\\wallpaper" + (d != wstr::npos && (sl == wstr::npos || d > sl) ? from.substr(d) : L".img");
    CreateDirectoryW(g_dataDir.c_str(), 0);
    if (_wcsicmp(from.c_str(), to.c_str()) && !CopyFileW(from.c_str(), to.c_str(), FALSE)) to = from;
    C.wallpaper = to;
    return true;
}

static void importOld() {
    std::string j = readFile(env(L"APPDATA") + L"\\clock-screensaver\\config.json");
    if (j.empty()) return;
    wstr v;
    auto num = [&](const char* k, int& t, int lo, int hi) { if (jsonGet(j, k, v)) t = max(lo, min(hi, _wtoi(v.c_str()))); };
    auto flag = [&](const char* k, int& t) { if (jsonGet(j, k, v)) t = v.compare(0, 4, L"true") == 0; };
    auto pick = [&](const char* k, int& t, const char* const* names, int n) { if (jsonGet(j, k, v)) for (int i = 0; i < n; i++) if (utf8(v) == names[i]) t = i; };
    static const char* const themes[] = { "dark", "light", "wallpaper" };
    pick("theme", C.theme, themes, 3);
    pick("clockPosition", C.pos, POS9, 9);
    pick("notificationPosition", C.corner, POS4, 4);
    num("wallpaperDim", C.dim, 0, 85); num("wallpaperBlur", C.blur, 0, 24); num("clockSize", C.size, 48, 240);
    num("notificationDuration", C.duration, 0, 3600); num("notificationMaxVisible", C.maxVisible, 1, 5);
    flag("showSeconds", C.seconds); flag("use24Hour", C.h24); flag("showDate", C.date); flag("notificationsEnabled", C.notif);
    flag("startFullscreen", C.startFs); flag("autoHideUi", C.autohide); flag("preventSleep", C.awake);
    if (jsonGet(j, "wallpaperFit", v)) C.contain = v == L"contain";
    if (jsonGet(j, "clockFont", v) && !v.empty() && v.size() < 32) C.font = v;
    if (jsonGet(j, "clockColor", v) && v.size() == 7 && v[0] == '#') C.color = wcstoul(v.c_str() + 1, 0, 16) & 0xFFFFFF;
    if (jsonGet(j, "wallpaperPath", v) && exists(v)) copyWallpaper(v);
}

// The app was called Digital Clock before version 3: take over its settings and wallpaper. The old folder stays as it is.
static void importRenamed(const wstr& old) {
    if (exists(g_dataDir + L"\\config.ini") || !exists(old + L"\\config.ini")) return;
    CreateDirectoryW(g_dataDir.c_str(), 0);
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((old + L"\\wallpaper.*").c_str(), &f);
    if (h != INVALID_HANDLE_VALUE) {
        do CopyFileW((old + L"\\" + f.cFileName).c_str(), (g_dataDir + L"\\" + f.cFileName).c_str(), TRUE); while (FindNextFileW(h, &f));
        FindClose(h);
    }
    CopyFileW((old + L"\\config.ini").c_str(), (g_dataDir + L"\\config.ini").c_str(), TRUE);
}

static void loadConfig() {
    g_dataDir = env(L"APPDATA") + L"\\PortableDesktop";
    const wstr old = env(L"APPDATA") + L"\\DigitalClock";
    importRenamed(old);
    std::vector<std::pair<std::string, std::string>> rest;
    std::string s = readFile(g_dataDir + L"\\config.ini");
    if (s.empty()) { importOld(); saveConfig(); }
    for (size_t p = 0; p < s.size();) {
        size_t e = s.find('\n', p);
        if (e == std::string::npos) e = s.size();
        std::string l = s.substr(p, e - p);
        p = e + 1;
        while (!l.empty() && l.back() == '\r') l.pop_back();
        size_t q = l.find('=');
        if (q == std::string::npos) continue;
        std::string k = l.substr(0, q), v = l.substr(q + 1);
        for (auto& i : INTS) if (k == i.k) C.*i.v = max(i.lo, min(i.hi, atoi(v.c_str())));
        if (k == "color") C.color = strtoul(v.c_str(), 0, 16) & 0xFFFFFF;
        if (k == "font" && !v.empty()) C.font = utf16(v.c_str());
        if (k == "wallpaper") C.wallpaper = utf16(v.c_str());
        rest.push_back({ k, v });
    }
    toolLengths(C.focusMin, C.breakMin, C.longMin);
    for (auto& r : rest) toolsLoad(r.first, r.second);
    if (C.wallpaper.compare(0, old.size() + 1, old + L"\\") == 0) {
        wstr moved = g_dataDir + C.wallpaper.substr(old.size());
        if (exists(moved)) { C.wallpaper = moved; saveConfig(); }
    }
    if (C.theme == WALL && !exists(C.wallpaper)) C.theme = DARK;
    if (C.base == WALL && !exists(C.wallpaper)) C.base = DARK;
}

// ================================================================ theme
struct Theme { uint32_t bg, fg; float muted; Col surface, border, hover, card; };
static const Theme THEMES[] = {
    { 0x000000, 0xFFFFFF, .65f, { 0x101013, .98f }, { 0xFFFFFF, .12f }, { 0xFFFFFF, .12f }, { 0x131316, .96f } },
    { 0xF5F5F7, 0x111827, .62f, { 0xFDFDFE, .98f }, { 0x0F172A, .10f }, { 0x0F172A, .08f }, { 0xFFFFFF, .96f } },
    { 0x000000, 0xFFFFFF, .78f, { 0x121216, .95f }, { 0xFFFFFF, .16f }, { 0xFFFFFF, .14f }, { 0x121216, .90f } },
};
static Media g_media;    // what is playing now
static bool g_coverOn;   // the song cover is the background right now
static int look() { return C.theme != COVER ? C.theme : g_coverOn ? WALL : C.base; }  // how things are drawn: DARK, LIGHT or WALL
static const Theme& T() { return THEMES[look()]; }
static Col fg(float a = 1) { return { T().fg, a }; }
static Col muted() { return { T().fg, T().muted }; }
static uint32_t clockColor() {  // the cover comes and goes by itself, so black and white swap along with it
    if (C.theme == COVER && look() == LIGHT && C.color == 0xFFFFFF) return 0x111827;
    if (C.theme == COVER && look() != LIGHT && C.color == 0x111827) return 0xFFFFFF;
    return C.color;
}
static const Col ACCENT = { 0x38BDF8, 1 }, INK = { 0x0B1120, 1 };

// ================================================================ window state
enum { TM_CLOCK = 1, TM_IDLE, TM_ANIM, TM_EXPIRE, TM_TRAY, TM_NOTIF, TM_NOTE, TM_OK, TM_POS, TM_VIS, TM_TOOL, TM_HUSH };
static HWND W;
static int cw, ch;  // client size, device pixels
static bool g_fs, g_idle, g_drawer, g_sizing;
static WINDOWPLACEMENT g_wp = { sizeof g_wp };
static float g_bar = 1;       // top bar opacity
static ULONGLONG g_lastTick;
static int g_hoverBtn = -1;
static wstr g_note;           // temporary message in the notification status line
static int g_view = V_CLOCK;  // clock, or the tool shown in its place

static float vw() { return cw / S; }
static float vh() { return ch / S; }
static void invalidate(float x, float y, float w, float h) {
    RECT r = { (int)floorf(x * S) - 1, (int)floorf(y * S) - 1, (int)ceilf((x + w) * S) + 1, (int)ceilf((y + h) * S) + 1 };
    InvalidateRect(W, &r, FALSE);
}
static void invalidateAll() { InvalidateRect(W, 0, FALSE); }
static void startAnim() { if (!g_lastTick) { g_lastTick = GetTickCount64(); SetTimer(W, TM_ANIM, USER_TIMER_MINIMUM, 0); } }

// ================================================================ wallpaper
static Surf g_wall;
static void buildWall() {
    g_wall.release();
    if (cw < 1 || ch < 1 || IsIconic(W)) return;
    g_coverOn = C.theme == COVER && loadImage(g_media.cover, cw, ch, g_wall);
    if (!g_coverOn && (look() != WALL || !loadImage(C.wallpaper, cw, ch, C.contain, g_wall))) return;
    blurColor(g_wall, (int)roundf((g_coverOn ? C.coverBlur : C.blur) * S * .58f));
}

// ================================================================ clock
static void dropShadow(Surf& im) {  // soft shadow keeps text readable over a picture
    if (!im.p) return;
    std::vector<uint8_t> a((size_t)im.w * im.h);
    int dy = (int)(4 * S);
    for (int y = dy; y < im.h; y++) for (int x = 0; x < im.w; x++) a[(size_t)y * im.w + x] = im.p[(size_t)(y - dy) * im.w + x] >> 24;
    blurMask(a.data(), im.w, im.h, (int)(8 * S));
    for (size_t i = 0; i < a.size(); i++) {
        uint32_t v = im.p[i], s = (uint32_t)(a[i] * .45f) * (255 - (v >> 24)) / 255;
        im.p[i] = v + (s << 24);
    }
}
static float edgePad() { return max(32.f, min(72.f, vw() * .06f)); }  // free space between the window edge and the clock or player
struct Box { float x, y, w, h; };
static struct { wstr time, date; Surf img; int x = 0, y = 0; Box box = {}; } K;  // box = the text itself, without the shadow margin
static void layoutPlayer(bool draw, bool newCover);

static void clockStrings(wstr& t, wstr& d) {
    if (g_view) { toolText(g_view, C.h24, t, d); return; }
    SYSTEMTIME s;
    GetLocalTime(&s);
    wchar_t b[128];
    int h = C.h24 ? s.wHour : (s.wHour % 12 ? s.wHour % 12 : 12);
    int n = swprintf(b, 128, C.seconds ? L"%02d:%02d:%02d" : L"%02d:%02d", h, s.wMinute, s.wSecond);
    if (!C.h24) swprintf(b + n, 128 - n, s.wHour < 12 ? L" AM" : L" PM");
    t = b;
    static const wchar_t* DE[] = { L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday" };
    static const wchar_t* ME[] = { L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December" };
    d.clear();
    if (C.date) {
        swprintf(b, 128, L"%ls, %ls %d, %d", DE[s.wDayOfWeek], ME[s.wMonth - 1], s.wDay, s.wYear);
        d = b;
    }
    wstr on = toolBrief(C.h24);
    if (!on.empty()) d += (d.empty() ? L"" : L"  \x2022  ") + on;
}

// ---------------------------------------------------------------- buttons and laps of the tools
struct Btn { ToolBtn b; float x, y, w; };
static std::vector<Btn> g_btns;
static Box g_btnBox, g_lapBox;
static int g_hoverTool = -1, g_lapTop;  // g_lapTop = first lap shown, counted from the newest
static const float BH = 34, ROWH = BH + 8, LAPH = 22;
static float btnAlpha() { return g_ringing ? 1 : g_bar; }  // they hide together with the top bar
static void invalidateTools() {
    invalidate(g_btnBox.x, g_btnBox.y, g_btnBox.w, g_btnBox.h);
    invalidate(g_lapBox.x, g_lapBox.y, g_lapBox.w, g_lapBox.h);
}
static TextOpt btnFont(int look) { TextOpt o; o.size = 13; o.weight = look == BL_PLAIN || look == BL_DISABLED ? 500 : 600; o.align = AL_CENTER; return o; }
static float toolRows() { return g_view == V_STOPWATCH || g_view == V_FOCUS ? 1.f : 2.f; }

static void layoutTools(const Box& area) {  // area = room for the buttons; laps go below it, or above the numbers
    g_btns.clear();
    g_btnBox = g_lapBox = {};
    if (!g_view) return;
    std::vector<ToolBtn> v;
    toolButtons(g_view, v);
    for (int row = 0; row < 2; row++) {
        size_t first = g_btns.size();
        float w = 0;
        for (auto& b : v) if (b.row == row) {
            float bw = max(row ? 58.f : b.act == A_REPEAT ? 70.f : 96.f, ceilf(textSize(b.text, 300, btnFont(BL_MAIN)).cx / S) + 24);
            g_btns.push_back({ b, w, area.y + row * ROWH, bw });
            w += bw + 8;
        }
        w -= 8;
        int col = C.pos % 3;
        float x = col == 0 ? area.x : col == 1 ? area.x + (area.w - w) / 2 : area.x + area.w - w;
        for (size_t i = first; i < g_btns.size(); i++) g_btns[i].x += x;
    }
    g_btnBox = area;
    for (auto& b : g_btns) { float r = max(g_btnBox.x + g_btnBox.w, b.x + b.w); g_btnBox.x = min(g_btnBox.x, b.x); g_btnBox.w = r - g_btnBox.x; }
    int n = (int)toolLaps().size();
    if (g_view != V_STOPWATCH || !n) return;
    float below = vh() - 20 - (area.y + area.h + 6), above = K.box.y - 52, room = C.pos / 3 == 2 || (below < LAPH * 3 && above > below) ? above : below;
    n = min(min(n, 5), (int)((room - 12) / LAPH));
    if (n < 1) return;
    float w = min(300.f, vw() - 2 * edgePad()), h = n * LAPH + 12;
    int col = C.pos % 3;
    g_lapBox = { col == 0 ? area.x : col == 1 ? area.x + (area.w - w) / 2 : area.x + area.w - w, room == above ? K.box.y - 6 - h : area.y + area.h + 6, w, h };
    g_lapTop = max(0, min((int)toolLaps().size() - n, g_lapTop));
}

static void drawTools(Surf& s) {
    if (!g_view) return;
    const bool wall = look() == WALL;
    float a = btnAlpha();
    if (a > 0) for (size_t i = 0; i < g_btns.size(); i++) {
        const Btn& b = g_btns[i];
        bool hov = (int)i == g_hoverTool && b.b.look != BL_DISABLED;
        Col bg = wall ? Col{ hov ? 0x34343Cu : 0x121216u, .72f } : Col{ T().hover.rgb, T().hover.a * (hov ? 1.8f : 1) }, ink = fg(), edge = T().border;
        if (b.b.look == BL_MAIN) { bg = { hov ? 0x7DD3FCu : ACCENT.rgb, 1 }; ink = INK; edge = { 0, 0 }; }
        if (b.b.look == BL_STOP) { bg = { hov ? 0xF87171u : 0xDC2626u, 1 }; ink = { 0xFFFFFF, 1 }; edge = { 0, 0 }; }
        if (b.b.look == BL_ON) edge = ACCENT;
        if (b.b.look == BL_DISABLED) ink.a = .35f;
        bg.a *= a; ink.a *= a; edge.a *= a;
        roundRect(s, b.x, b.y, b.w, BH, 10, bg, edge);
        text(s, b.b.text, b.x, b.y + 8, b.w, ink, btnFont(b.b.look));
    }
    if (g_lapBox.h <= 0) return;
    const auto& l = toolLaps();
    roundRect(s, g_lapBox.x, g_lapBox.y, g_lapBox.w, g_lapBox.h, 10, wall ? Col{ 0x121216, .72f } : Col{ T().hover.rgb, T().hover.a * .6f }, T().border);
    TextOpt o;
    o.size = 13;
    for (int r = 0, n = (int)(g_lapBox.h / LAPH); r < n; r++) {
        int i = (int)l.size() - 1 - g_lapTop - r;
        if (i < 0) break;
        float x = g_lapBox.x + 14, y = g_lapBox.y + 8 + r * LAPH, w = g_lapBox.w - 28;
        o.align = AL_LEFT; text(s, L"Lap " + std::to_wstring(i + 1), x, y, w, muted(), o);
        o.align = AL_CENTER; text(s, toolHundredths(l[i] - (i ? l[i - 1] : 0)), x, y, w, fg(), o);
        o.align = AL_RIGHT; text(s, toolHundredths(l[i]), x, y, w, muted(), o);
    }
}

static int hitTool(float x, float y) {
    if (!g_view || btnAlpha() < .5f) return -1;
    for (size_t i = 0; i < g_btns.size(); i++) { auto& b = g_btns[i]; if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + BH) return b.b.look == BL_DISABLED ? -1 : (int)i; }
    return -1;
}

static void invalidateClock() {
    if (!K.img.p) return;
    RECT r = { K.x, K.y, K.x + K.img.w, K.y + K.img.h };
    InvalidateRect(W, &r, FALSE);
}

// Redraws the clock picture, only when the visible text or a setting changed.
static void updateClock(bool force) {
    wstr t, d;
    clockStrings(t, d);
    if (!force && t == K.time && d == K.date) return;
    K.time = t; K.date = d;
    invalidateClock();
    if (cw < 1 || ch < 1) return;

    invalidateTools();
    float pad = edgePad(), avail = max(100.f, vw() - pad * 2) * S, size = (float)C.size, room = g_view ? toolRows() * ROWH + 14 : 0;  // room = for the buttons under the numbers
    if (g_view) size = max(48.f, min(size, (vh() - max(56.f, pad) - pad - room - 14) / 1.21f));
    BigText m = bigTextSize(t, C.font.c_str(), size);
    if (m.w > avail) { size *= avail / m.w; m = bigTextSize(t, C.font.c_str(), size); }
    TextOpt o;
    o.size = max(13.f, roundf(size * .14f)); o.family = C.font.c_str();
    SIZE ds = {};
    if (g_view) o.size = min(24.f, o.size);
    if (!d.empty()) ds = textSize(d, avail / S, o);
    float lineH = size * 1.02f * S;
    int w = max(m.w, (int)ds.cx), h = (int)ceilf(lineH + (d.empty() ? 0 : 12 * S + ds.cy) + room * S), P = (int)(pad * S);
    int col = C.pos % 3, row = C.pos / 3;
    int x = col == 0 ? P : col == 1 ? (cw - w) / 2 : cw - P - w;
    int y = row == 0 ? P : row == 1 ? (ch - h) / 2 : ch - P - h;
    if (g_view) y = max(y, (int)(48 * S));  // not under the tabs
    K.box = { x / S, y / S, w / S, h / S };
    layoutTools({ K.box.x, K.box.y + K.box.h - room + 14, K.box.w, max(0.f, room - 14 - 8) });
    h -= (int)(room * S);
    int M = (int)(40 * S) + (int)(size * S * .2f);  // room for the shadow and tall glyphs

    Surf txt;
    txt.alloc(x - M, y - M, w + 2 * M, h + 2 * M);
    if (!txt.p) return;
    float tx = (float)(col == 0 ? x : col == 1 ? x + (w - m.w) / 2 : x + w - m.w);
    bigText(txt, t, C.font.c_str(), size, tx, y + (lineH - m.h) / 2 + m.ascent, { clockColor(), 1 });
    if (!d.empty()) {
        o.align = col == 0 ? AL_LEFT : col == 1 ? AL_CENTER : AL_RIGHT;
        text(txt, d, x / S, (y + lineH) / S + 12, w / S + 1, { clockColor(), .72f }, o);
    }
    if (look() == WALL) dropShadow(txt);
    if (g_view) {  // the player has to stay clear of the buttons and laps too
        float r = K.box.x + K.box.w, b = K.box.y + K.box.h;
        for (const Box& o : { g_btnBox, g_lapBox }) if (o.h > 0) { r = max(r, o.x + o.w); b = max(b, o.y + o.h); K.box.x = min(K.box.x, o.x); K.box.y = min(K.box.y, o.y); }
        K.box.w = r - K.box.x; K.box.h = b - K.box.y;
        invalidateTools();
    }
    K.img.release();
    K.img = txt;
    K.x = txt.x; K.y = txt.y;
    invalidateClock();
    layoutPlayer(false, false);
}

static void scheduleClock() {
    updateClock(false);
    SYSTEMTIME s;
    GetLocalTime(&s);
    // Wake exactly at the next second, or the next minute when seconds are hidden.
    UINT wait = (C.seconds && !g_view ? 0 : (59 - s.wSecond) * 1000) + 1000 - s.wMilliseconds, tool = toolNext(g_view);
    SetTimer(W, TM_CLOCK, (tool ? min(tool, wait) : wait) + 5, 0);
}

// ================================================================ media player
// Drawn straight onto the background like the clock: same colour, same font, no card around it.
static const float SH = 26;              // margin around a notification card for its shadow
static const float PW = 380, PH = 114;   // player at 100 %
static const float PX = 132, PM = 28;    // where the text starts; margin around the pictures for the shadow
static const float SEEKY = 90;
enum { PB_PREV, PB_PLAY, PB_NEXT, PB_COVER, PB_COUNT, PB_SEEK = PB_COUNT };
static struct { Surf img, art, ctl; float x, y, w, h, k, a; } P;  // img = cover and text, ctl = buttons and time; k = scale, a = opacity
static int g_hoverPl = -1;
static int64_t g_seek = -1;  // position while the time slider is dragged

static bool watching() { return C.media || C.theme == COVER || C.vis; }
static bool g_noRoom;  // the buttons of a tool fill the window: the player waits until there is room again
static bool playerWanted() { return g_media.active && !g_noRoom && (C.media == MP_ALWAYS || (C.media == MP_AUTO && (!g_idle || g_drawer || g_seek >= 0))); }
static void invalidatePlayer() { if (P.img.p) invalidate(P.x - PM, P.y - PM, P.w + PM * 2, P.h + PM * 2); }

static void cardBase(Surf& img, float w, float h) {
    if (look() != DARK) {
        softShadow(img, SH, SH + 5, w, h, 14, SH - 6, look() == LIGHT ? .16f : .40f);
        for (int y = (int)((SH + 1) * S); y < (int)((SH + h - 1) * S); y++)  // clear under the card so its colour is not muddied by the shadow
            for (int x = (int)((SH + 14) * S); x < (int)((SH + w - 14) * S); x++) img.p[(size_t)y * img.w + x] = 0;
    }
    roundRect(img, SH, SH, w, h, 14, T().card, T().border);
}

// Finds the spot for a player of scale k: where the user wants it, or next to that when the clock is in the way.
static bool placePlayer(float k, float& x, float& y) {
    float w = PW * k, h = PH * k, pad = edgePad(), top = max(56.f, pad), bottom = vh() - pad - h;
    int row = C.mediaPos / 3, col = C.mediaPos % 3;
    auto left = [&](int c) { return c == 0 ? pad : c == 1 ? (vw() - w) / 2 : vw() - pad - w; };
    auto hits = [&](float X, float Y) { return X < K.box.x + K.box.w + 16 && X + w + 16 > K.box.x && Y < K.box.y + K.box.h + 12 && Y + h + 12 > K.box.y; };
    x = left(col); y = row == 0 ? top : row == 1 ? (vh() - h) / 2 : bottom;
    if (!hits(x, y)) return true;
    static const int OTHER[3][2] = { { 1, 2 }, { 0, 2 }, { 1, 0 } };
    for (int c : OTHER[col]) if (!hits(left(c), y)) { x = left(c); return true; }
    float above = K.box.y - 20 - h, below = K.box.y + K.box.h + 20;
    if (row == 2 && above >= top) y = above;
    else if (below <= bottom) y = below;
    else if (above >= top) y = above;
    else return false;
    return true;
}

static wstr clockTime(int64_t ms) {
    wchar_t b[32];
    int t = (int)(ms / 1000);
    if (t >= 3600) swprintf(b, 32, L"%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60); else swprintf(b, 32, L"%d:%02d", t / 60, t % 60);
    return b;
}
static bool playerCan(int b) {
    return b == PB_SEEK ? g_media.canSeek && g_media.length > 0 : b == PB_COVER ? !g_media.cover.empty() || C.theme == COVER :
           b == PB_PLAY ? g_media.canToggle : b == PB_PREV ? g_media.canPrev : g_media.canNext;
}
static float btnX(int b) { return b == PB_COVER ? PW - 10 : PX + 9 + b * 42; }

// Redraws the buttons and the time, only when something visible in them changed.
static void updateControls() {
    struct Key { int64_t len; int look, hover, bar, sec, flags; uint32_t color; float k; };
    static Key old;
    bool run = playerWanted() && g_media.playing && g_media.length > 0 && !IsIconic(W);
    if (run) SetTimer(W, TM_POS, 250, 0); else KillTimer(W, TM_POS);
    if (!P.img.p || !g_media.active) return;
    const float k = P.k, len = (float)g_media.length;
    int64_t now = g_seek >= 0 ? g_seek : g_media.now();
    float done = len > 0 ? now / len : 0;
    Key key;
    memset(&key, 0, sizeof key);
    key.len = g_media.length; key.look = look(); key.hover = g_hoverPl; key.bar = (int)(done * (PW - PX) * k * S); key.sec = (int)(now / 1000); key.color = clockColor(); key.k = k;
    key.flags = (int)g_media.playing | (int)(g_seek >= 0) << 1 | (int)(C.theme == COVER) << 2;
    for (int b = 0; b <= PB_SEEK; b++) key.flags |= (int)playerCan(b) << (3 + b);
    if (P.ctl.p && !memcmp(&key, &old, sizeof key)) return;
    old = key;

    float x0 = PX - 14, y0 = 44;
    P.ctl.release();
    P.ctl.alloc((int)((x0 * k - PM / 2) * S), (int)((y0 * k - PM / 2) * S), (int)(((PW - x0) * k + PM * 1.5f) * S), (int)(((PH - y0) * k + PM * 1.5f) * S));
    Surf& s = P.ctl;
    if (!s.p) return;
    uint32_t rgb = clockColor();
    for (int b = 0; b < PB_COUNT; b++) {
        bool can = playerCan(b), hov = can && g_hoverPl == b;
        float x = btnX(b) * k, y = 62 * k, z = k * (hov ? 1.15f : 1);
        Col c = { rgb, can ? hov ? 1 : .85f : .25f };
        if (b == PB_PLAY) {
            if (g_media.playing) { roundRect(s, x - 7.5f * z, y - 10 * z, 5 * z, 20 * z, 1.5f * z, c); roundRect(s, x + 2.5f * z, y - 10 * z, 5 * z, 20 * z, 1.5f * z, c); }
            else { float t[] = { x - 7 * z, y - 11 * z, x + 11 * z, y, x - 7 * z, y + 11 * z }; triangle(s, t, c); }
        } else if (b == PB_COVER) {  // picture frame; blue while the cover is the background
            Col i = C.theme == COVER ? ACCENT : c;
            float f[] = { x - 8 * z, y - 7 * z, x + 8 * z, y - 7 * z, x + 8 * z, y + 7 * z, x - 8 * z, y + 7 * z };
            float m[] = { x - 7 * z, y + 4.5f * z, x - 2.5f * z, y - .5f * z, x + 1.5f * z, y + 3.5f * z, x + 4 * z, y + 1 * z, x + 7 * z, y + 4.5f * z };
            line(s, f, 4, true, 1.5f * z, i); line(s, m, 5, false, 1.5f * z, i); circle(s, x + 3.5f * z, y - 3 * z, 1.4f * z, 0, i);
        } else {
            float d = b == PB_NEXT ? z : -z, t[] = { x - 7 * d, y - 7.5f * z, x + 5 * d, y, x - 7 * d, y + 7.5f * z };
            if (d < 0) { std::swap(t[0], t[4]); std::swap(t[1], t[5]); }  // keep the corners clockwise
            triangle(s, t, c);
            roundRect(s, x + 6 * d - 1.2f * z, y - 7.5f * z, 2.4f * z, 15 * z, 1.2f * z, c);
        }
    }
    if (len > 0) {
        bool hov = playerCan(PB_SEEK) && (g_hoverPl == PB_SEEK || g_seek >= 0);
        float x = PX * k, w = (PW - PX) * k, y = SEEKY * k, t = (hov ? 5 : 3.5f) * k;
        roundRect(s, x, y - t / 2, w, t, t / 2, { rgb, .25f });
        if (done > 0) roundRect(s, x, y - t / 2, max(t, w * done), t, t / 2, { rgb, .92f });
        if (playerCan(PB_SEEK)) circle(s, x + w * done, y, (hov ? 7 : 5) * k, 0, { rgb, 1 });
        TextOpt o;
        o.size = 11 * k; o.family = C.font.c_str();
        text(s, clockTime(now), x, y + 8 * k, w / 2, { rgb, .72f }, o);
        o.align = AL_RIGHT;
        text(s, clockTime(g_media.length), x + w / 2, y + 8 * k, w / 2, { rgb, .72f }, o);
    }
    if (look() == WALL) dropShadow(s);
    invalidatePlayer();
}

// Sizes, places and draws the player. draw = the song, a colour or a font changed.
static void layoutPlayer(bool draw, bool newCover) {
    if (!g_media.active || cw < 1 || !C.media) return;  // when the music ends the old picture stays for the fade-out
    float pad = edgePad(), k = min(C.mediaSize / 100.f, min((vw() - pad * 2) / PW, (vh() - 56 - pad) / PH)), x, y, full = k;
    bool noRoom = false;
    while (!placePlayer(k, x, y)) {  // no room beside the clock: make it a little smaller
        k *= .94f;
        if (k < .6f) { k = min(full, .8f); placePlayer(k, x, y); noRoom = g_view != 0; break; }
    }
    if (noRoom != g_noRoom) { g_noRoom = noRoom; startAnim(); }
    if (noRoom && P.img.p && !draw) return;  // fades out where it is
    if (!draw && P.img.p && k == P.k && x == P.x && y == P.y) return;
    invalidatePlayer();
    P.x = x; P.y = y;
    if (draw || !P.img.p || k != P.k) {
        P.k = k; P.w = PW * k; P.h = PH * k;
        int n = (int)roundf(PH * k * S);
        if (newCover || P.art.w != n) {
            P.art.release();
            if (loadImage(g_media.cover, n, n, P.art)) roundCorners(P.art, 10 * k);
        }
        P.img.release();
        P.img.alloc(0, 0, (int)ceilf((P.w + PM * 2) * S), (int)ceilf((P.h + PM * 2) * S));
        if (!P.img.p) return;
        uint32_t rgb = clockColor();
        if (P.art.p) blit(P.img, P.art, (int)roundf(PM * S), (int)roundf(PM * S), 1);
        else {  // no cover: a music note
            float stem[] = { PM + 47 * k, PM + 76 * k, PM + 47 * k, PM + 37 * k, PM + 77 * k, PM + 31 * k, PM + 77 * k, PM + 70 * k };
            roundRect(P.img, PM, PM, PH * k, PH * k, 10 * k, { rgb, .10f });
            line(P.img, stem, 4, false, 4 * k, { rgb, .7f });
            circle(P.img, PM + 40 * k, PM + 76 * k, 8.5f * k, 0, { rgb, .7f });
            circle(P.img, PM + 70 * k, PM + 70 * k, 8.5f * k, 0, { rgb, .7f });
        }
        TextOpt a, b;
        a.size = 17 * k; a.weight = 600; b.size = 12.5f * k;
        a.family = b.family = C.font.c_str();
        bool one = g_media.artist.empty();
        text(P.img, g_media.title, PM + PX * k, PM + (one ? 8 : -3) * k, (PW - PX) * k, { rgb, 1 }, a);
        if (!one) text(P.img, g_media.artist, PM + PX * k, PM + 22 * k, (PW - PX) * k, { rgb, .72f }, b);
        if (look() == WALL) dropShadow(P.img);
        P.ctl.release();
        updateControls();
    }
    invalidatePlayer();
    startAnim();  // notification cards may have to move out of the way
}

static int hitPlayer(float x, float y) {
    if (P.a < .5f || !P.img.p || !playerWanted()) return -1;
    x = (x - P.x) / P.k; y = (y - P.y) / P.k;
    if (fabsf(y - SEEKY) <= 9 && x >= PX - 6 && x <= PW + 6) return playerCan(PB_SEEK) ? PB_SEEK : -1;
    for (int b = 0; b < PB_COUNT; b++) if (fabsf(x - btnX(b)) <= 18 && fabsf(y - 62) <= 17) return playerCan(b) ? b : -1;
    return -1;
}
static void seekTo(float x) {
    g_seek = (int64_t)(max(0.f, min(1.f, ((x - P.x) / P.k - PX) / (PW - PX))) * g_media.length);
    updateControls();
}
static void endSeek(bool commit) {
    if (g_seek < 0) return;
    if (commit) { g_media.pos = g_seek; g_media.at = GetTickCount64(); mediaSeek(g_seek); }
    g_seek = -1;
    updateControls();
}

static void drawPlayer(Surf& s) {
    if (P.a <= 0 || !P.img.p) return;
    blit(s, P.img, (int)roundf((P.x - PM) * S), (int)roundf((P.y - PM) * S), P.a);
    blit(s, P.ctl, (int)roundf(P.x * S) + P.ctl.x, (int)roundf(P.y * S) + P.ctl.y, P.a);
}

// ================================================================ audio visualizer
static float g_level[BANDS];
static float visFull() { return ch * C.visHeight / 100.f; }
static void invalidateVis(float level) { RECT r = { 0, ch - (int)ceilf(visFull() * level) - 2, cw, ch }; InvalidateRect(W, &r, FALSE); }

static void visTick() {
    float to[BANDS], before = 0, after = 0;
    audioLevels(to);
    for (int i = 0; i < BANDS; i++) {
        before = max(before, g_level[i]);
        g_level[i] += (to[i] - g_level[i]) * (to[i] > g_level[i] ? .55f : .2f);  // quick to rise, slow to fall
        if (g_level[i] < .003f) g_level[i] = 0;
        after = max(after, g_level[i]);
    }
    if (max(before, after) > 0) invalidateVis(max(before, after));
    else if (!C.vis || !g_media.playing) KillTimer(W, TM_VIS);
}

// Listens only while music plays and the bars can be seen.
static void visSync() {
    if (C.vis && g_media.playing && !IsIconic(W)) { audioStart(); SetTimer(W, TM_VIS, 33, 0); }
    else audioStop();
}

static void drawVis(Surf& s) {  // low tones in the middle, high tones towards both sides
    float full = visFull(), top = 0;
    for (float l : g_level) top = max(top, l);
    if (!C.vis || top <= 0 || s.cy1 <= ch - full * top) return;
    static std::vector<float> tall, op;
    tall.assign(cw, 0);
    op.assign(cw, 1);
    if (P.a > 0 && P.img.p && (P.y + P.h) * S > ch - full) {  // fainter behind the player, so its text stays easy to read
        float a = (P.x - 10) * S, b = (P.x + P.w + 14) * S, soft = 50 * S;
        for (int x = 0; x < cw; x++) op[x] = 1 - .75f * P.a * max(0.f, min(1.f, 1 - max(a - x, x - b) / soft));
    }
    const int n = BANDS * 2;
    auto level = [](int i) { return g_level[i < BANDS ? BANDS - 1 - i : i - BANDS]; };
    if (C.vis == VIS_BARS) {
        float pitch = (float)cw / n;
        int w = max(1, (int)roundf(pitch * .6f));
        for (int i = 0; i < n; i++) {
            int x0 = (int)((i + .2f) * pitch);
            float h = level(i) * full, r = w / 2.f;
            for (int j = 0; j < w && x0 + j < cw; j++) {
                float d = j + .5f - r;
                tall[x0 + j] = h > 0 ? max(0.f, h - r + sqrtf(max(0.f, r * r - d * d))) : 0;  // rounded top
            }
        }
        columns(s, tall.data(), op.data(), ch, full, { clockColor(), .42f }, 0);
    } else {
        for (int x = 0; x < cw; x++) {
            float p = (x + .5f) * n / cw - .5f;
            int i = (int)floorf(p);
            float t = p - i, u = 1 - t;
            auto at = [&](int j) { return level(max(0, min(n - 1, j))); };
            tall[x] = (u * u * u * at(i - 1) + (4 - 6 * t * t + 3 * t * t * t) * at(i) + (4 - 6 * u * u + 3 * u * u * u) * at(i + 1) + t * t * t * at(i + 2)) / 6 * full;  // smooth curve
        }
        columns(s, tall.data(), op.data(), ch, full, { clockColor(), .30f }, .45f);
    }
}

// ================================================================ notification cards
struct Card { Surf img; float w, h, y; ULONGLONG born, expire, leaving; bool placed; };
static std::vector<Card*> g_cards;

static float cardW() { return min(360.f, vw() - 40); }

static Card* makeCard(const Toast& t) {
    Card* c = new Card();
    float w = cardW(), tx = 61, tw = w - tx - 15;
    wstr body = t.body, title = t.title;
    for (auto& ch_ : body) if (ch_ == '\n' || ch_ == '\r') ch_ = ' ';
    for (auto& ch_ : title) if (ch_ == '\n' || ch_ == '\r') ch_ = ' ';
    if (body.size() > 600) body.resize(600);
    if (title.size() > 200) title.resize(200);
    TextOpt oa, ot, ob, om;
    oa.size = 11; oa.weight = 600; om.size = 11; ot.size = 13.5f; ot.weight = 600; ob.size = 12.5f; ob.maxLines = 2;
    float th = textSize(title, tw, ot).cy / S, bh = body.empty() ? 0 : textSize(body, tw, ob).cy / S + 2;
    float h = 13 * 2 + max(34.f, 15 + 3 + th + bh);
    c->w = w; c->h = h;
    c->img.alloc(0, 0, (int)ceilf((w + SH * 2) * S), (int)ceilf((h + SH * 2) * S));
    cardBase(c->img, w, h);
    float x = SH, y = SH + 13;

    bool pic = false;
    if (!t.image.empty() && exists(t.image)) {
        Surf im;
        int n = (int)roundf(34 * S);
        if (loadImage(t.image, n, n, false, im)) {
            roundCorners(im, 10);
            blit(c->img, im, (int)roundf((x + 15) * S), (int)roundf(y * S), 1);
            pic = true;
        }
        im.release();
    }
    if (!pic) {
        roundRect(c->img, x + 15, y, 34, 34, 10, { t.accent, 1 });
        wstr l = t.app.empty() ? L"N" : t.app.substr(0, t.app[0] >= 0xD800 && t.app[0] < 0xDC00 ? 2 : 1);
        CharUpperBuffW(&l[0], (DWORD)l.size());
        TextOpt ol;
        ol.size = 14; ol.weight = 700; ol.align = AL_CENTER;
        text(c->img, l, x + 15, y + 7.5f, 34, { 0xFFFFFF, 1 }, ol);
    }
    FILETIME lf; SYSTEMTIME st;
    FileTimeToLocalFileTime(&t.time, &lf); FileTimeToSystemTime(&lf, &st);
    wchar_t tm[32];
    if (C.h24) swprintf(tm, 32, L"%02d:%02d", st.wHour, st.wMinute);
    else swprintf(tm, 32, L"%02d:%02d %ls", st.wHour % 12 ? st.wHour % 12 : 12, st.wMinute, st.wHour < 12 ? L"AM" : L"PM");
    float mw = textSize(tm, tw, om).cx / S + 1;
    wstr app = t.app;
    if (!app.empty()) CharUpperBuffW(&app[0], (DWORD)app.size());
    text(c->img, app, x + tx, y, tw - mw - 8, muted(), oa);
    text(c->img, tm, x + tx + tw - mw, y, mw + 2, muted(), om);
    text(c->img, title, x + tx, y + 18, tw, fg(), ot);
    if (!body.empty()) text(c->img, body, x + tx, y + 18 + th + 2, tw, muted(), ob);
    return c;
}

static float cardX() { return C.corner % 2 ? vw() - 24 - cardW() : 24; }
static void invalidateCard(Card* c) { invalidate(cardX() - SH, c->y - SH - 12, c->w + SH * 2, c->h + SH * 2 + 24); }

// Where each card belongs; the newest is furthest from the corner, as before.
static float cardTarget(size_t idx) {
    bool top = C.corner < 2;
    float y = top ? 56 : vh() - 24;
    int row = P.y + P.h / 2 < vh() / 2 ? 0 : 2;
    if (playerWanted() && P.img.p && row == (top ? 0 : 2) && C.mediaPos / 3 != 1 && P.x < cardX() + cardW() && P.x + P.w > cardX())
        y = top ? P.y + P.h + 10 : P.y - 10;  // stack next to the media player, not over its buttons
    for (size_t i = 0; i <= idx; i++) {
        if (g_cards[i]->leaving && i != idx) continue;
        if (!top) y -= g_cards[i]->h;
        if (i == idx) return y;
        y += top ? g_cards[i]->h + 10 : -10;
    }
    return y;
}

static void armExpiry() {
    ULONGLONG next = 0, now = GetTickCount64();
    for (auto c : g_cards) if (!c->leaving && c->expire && (!next || c->expire < next)) next = c->expire;
    if (next) SetTimer(W, TM_EXPIRE, (UINT)(next > now ? next - now + 5 : 10), 0); else KillTimer(W, TM_EXPIRE);
}

static void dismiss(Card* c) { if (!c->leaving) { c->leaving = GetTickCount64(); startAnim(); } }

static void showToast(const Toast& t) {
    if (!C.notif || IsIconic(W) || cw < 1) return;
    int live = 0;
    for (auto c : g_cards) if (!c->leaving) live++;
    for (auto c : g_cards) if (!c->leaving && live >= C.maxVisible) { dismiss(c); live--; }
    Card* c = makeCard(t);
    c->born = GetTickCount64();
    c->expire = C.duration > 0 ? c->born + C.duration * 1000ULL : 0;
    g_cards.push_back(c);
    c->y = cardTarget(g_cards.size() - 1);
    invalidateCard(c);
    armExpiry();
    startAnim();
}

static void clearCards() {
    for (auto c : g_cards) { c->img.release(); delete c; }
    g_cards.clear();
}

// ================================================================ animation (timer runs only while something moves)
static void animTick() {
    ULONGLONG now = GetTickCount64();
    float dt = (float)(now - g_lastTick);
    g_lastTick = now;
    bool busy = false;
    float want = g_idle && !g_drawer && C.autohide ? 0.f : 1.f, pl = playerWanted() ? 1.f : 0.f;
    if (g_bar != want) {
        float step = dt / 220;
        g_bar = want > g_bar ? min(want, g_bar + step) : max(want, g_bar - step);
        invalidate(0, 0, vw(), 46);
        invalidateTools();
        busy = g_bar != want;
    }
    if (P.a != pl) {
        P.a = pl > P.a ? min(pl, P.a + dt / 220) : max(pl, P.a - dt / 220);
        invalidatePlayer();
        updateControls();
        busy |= P.a != pl;
        if (P.a <= 0 && !g_media.active) { P.img.release(); P.art.release(); P.ctl.release(); }
    }
    for (size_t i = 0; i < g_cards.size();) {
        Card* c = g_cards[i];
        if (c->leaving && now - c->leaving >= 200) {
            invalidateCard(c);
            c->img.release();
            delete c;
            g_cards.erase(g_cards.begin() + i);
            busy = true;
            continue;
        }
        float t = cardTarget(i);
        bool moving = c->leaving || now - c->born < 320;
        if (!c->leaving && fabsf(t - c->y) > .3f) {
            invalidateCard(c);
            c->y += (t - c->y) * min(1.f, dt / 70);
            if (fabsf(t - c->y) <= .5f) c->y = t;
            moving = true;
        }
        if (moving) { invalidateCard(c); busy = true; }
        i++;
    }
    if (!busy) { KillTimer(W, TM_ANIM); g_lastTick = 0; }
}

// ================================================================ top bar
enum { B_FULL, B_THEME, B_SET, B_MIN, B_MAX, B_CLOSE, B_COUNT, B_TAB = B_COUNT };  // B_TAB + view = the tabs in the middle
static const float CAPW = 94;  // minimize, maximize and close: three 30-wide buttons, 2 apart
static bool btnRect(int b, float& x) {
    float r = vw() - 14;
    if (b >= B_MIN) { if (g_fs) return false; x = r - 30 - (B_CLOSE - b) * 32; return true; }
    if (!g_fs) r -= CAPW + 13 + 4;
    x = r - 30 - (B_SET - b) * 34;
    return true;
}

static const wchar_t* const TABS[V_COUNT] = { L"Clock", L"Timer", L"Stopwatch", L"Focus", L"Alarm" };
static TextOpt tabFont() { TextOpt o; o.size = 12.5f; o.weight = 600; o.align = AL_CENTER; return o; }
static bool tabRect(int v, float& x, float& w) {  // centred, or as far right as the buttons allow
    static float wide[V_COUNT], scale;
    if (scale != S) { scale = S; for (int i = 0; i < V_COUNT; i++) wide[i] = ceilf(textSize(TABS[i], 200, tabFont()).cx / S) + 20; }
    float all = 0, right;
    for (float t : wide) all += t + 2;
    btnRect(B_FULL, right);
    x = min((vw() - all) / 2, right - 10 - all);
    for (int i = 0; i < v; i++) x += wide[i] + 2;
    w = wide[v];
    return true;
}

static void icon(Surf& s, int b, float x, float y, Col c) {
    float k = 16 / 24.f, w = 1.8f * k;
    x += 7; y += 7;
    auto L = [&](std::initializer_list<float> p, bool closed = false) {
        float q[48]; int n = 0;
        for (float v : p) { q[n] = (n % 2 ? y : x) + v * k; n++; }
        line(s, q, n / 2, closed, w, c);
    };
    switch (b) {
    case B_FULL:
        if (g_fs) { L({ 8, 3, 8, 6, 7.4f, 7.4f, 6, 8, 3, 8 }); L({ 21, 8, 18, 8, 16.6f, 7.4f, 16, 6, 16, 3 }); L({ 16, 21, 16, 18, 16.6f, 16.6f, 18, 16, 21, 16 }); L({ 3, 16, 6, 16, 7.4f, 16.6f, 8, 18, 8, 21 }); }
        else { L({ 8, 3, 5, 3, 3.6f, 3.6f, 3, 5, 3, 8 }); L({ 21, 8, 21, 5, 20.4f, 3.6f, 19, 3, 16, 3 }); L({ 16, 21, 19, 21, 20.4f, 20.4f, 21, 19, 21, 16 }); L({ 3, 16, 3, 19, 3.6f, 20.4f, 5, 21, 8, 21 }); }
        break;
    case B_THEME:
        if (C.theme == LIGHT) {  // moon
            float q[80]; int n = 0;
            for (int i = 0; i <= 22; i++) { float a = 5 + i * 266.f / 22; a *= 3.14159f / 180; q[n++] = x + (12 + 9 * cosf(a)) * k; q[n++] = y + (12 + 9 * sinf(a)) * k; }
            for (int i = 1; i < 12; i++) { float a = -109 - i * 200.f / 12 + 0; a = (a - 40) * 3.14159f / 180; q[n++] = x + (17 + 7 * cosf(a)) * k; q[n++] = y + (7.6f + 7 * sinf(a)) * k; }
            line(s, q, n / 2, true, w, c);
        } else {
            circle(s, x + 8, y + 8, 4 * k, w, c);
            for (int i = 0; i < 8; i++) { float a = i * .785398f, q[4] = { x + 8 + cosf(a) * 8 * k, y + 8 + sinf(a) * 8 * k, x + 8 + cosf(a) * 10 * k, y + 8 + sinf(a) * 10 * k }; line(s, q, 2, false, w, c); }
        }
        break;
    case B_SET: {
        circle(s, x + 8, y + 8, 3 * k, w, c);
        float q[64]; int n = 0;
        for (int i = 0; i < 8; i++)
            for (int j = 0; j < 4; j++) {
                static const float off[] = { -.26f, -.17f, .17f, .26f }, rad[] = { 7.4f, 10.2f, 10.2f, 7.4f };
                float a = i * .785398f + off[j];
                q[n++] = x + 8 + cosf(a) * rad[j] * k; q[n++] = y + 8 + sinf(a) * rad[j] * k;
            }
        line(s, q, 32, true, w, c);
        break;
    }
    case B_MIN: L({ 6, 12, 18, 12 }); break;
    case B_MAX:
        if (IsZoomed(W)) { L({ 5, 9, 15, 9, 15, 19, 5, 19 }, true); L({ 9, 9, 9, 5, 19, 5, 19, 15, 15, 15 }); }  // restore
        else L({ 6, 6, 18, 6, 18, 18, 6, 18 }, true);
        break;
    case B_CLOSE: L({ 6, 6, 18, 18 }); L({ 18, 6, 6, 18 }); break;
    }
}

static void drawBar(Surf& s) {
    if (g_bar <= 0 || s.cy0 >= 46 * S) return;
    TextOpt o;
    o.size = 13; o.weight = 600;
    float tx, tw;
    tabRect(0, tx, tw);
    if (tx > 14 + 125) text(s, L"Portable Desktop", 14, 14, 200, fg(.88f * g_bar), o);
    for (int v = 0; v < V_COUNT; v++) {
        tabRect(v, tx, tw);
        bool h = g_hoverBtn == B_TAB + v, on = g_view == v;
        if (on || h) roundRect(s, tx, 9, tw, 28, 8, { T().hover.rgb, T().hover.a * g_bar * (on ? 1.3f : .7f) });
        text(s, TABS[v], tx, 14.5f, tw, fg((on || h ? 1 : .72f) * g_bar), tabFont());
        if (toolOn(v)) circle(s, tx + tw - 6, 14, 2.5f, 0, { ACCENT.rgb, g_bar });  // it is running
    }
    for (int b = 0; b < B_COUNT; b++) {
        float x;
        if (!btnRect(b, x)) continue;
        bool h = g_hoverBtn == b;
        if (h) roundRect(s, x, 8, 30, 30, 8, b == B_CLOSE ? Col{ 0xEF4444, .85f * g_bar } : Col{ T().hover.rgb, T().hover.a * g_bar });
        icon(s, b, x, 8, h && b == B_CLOSE ? Col{ 0xFFFFFF, g_bar } : fg((h ? 1 : .72f) * g_bar));
    }
    if (!g_fs) fillRect(s, vw() - 14 - CAPW - 7, 8, 1, 30, { T().border.rgb, T().border.a * g_bar });
}

// ================================================================ settings drawer
enum Kind { K_LABEL, K_HEAD, K_VALUE, K_SELECT, K_SLIDER, K_COLOR, K_SWATCH, K_POS, K_CORNER, K_SEGBOX, K_SEG, K_TOGGLE, K_BUTTON, K_GHOST, K_PILL, K_DETAIL, K_PANEL, K_RULE };
enum Id { I_NONE, I_FONT, I_SIZE, I_COLOR, I_SWATCH, I_POS, I_24H, I_SEC, I_DATE, I_THEME, I_PICK, I_FIT, I_DIM, I_BLUR, I_NOTIF, I_CORNER, I_DUR, I_MAX, I_REAL, I_LAST, I_MOCK, I_FS, I_HIDE, I_AWAKE, I_RESET, I_CLOSE, I_CDIM, I_CBLUR, I_MEDIA, I_MPOS, I_MSIZE, I_VIS, I_VISH, I_VOL, I_FOCUS, I_BREAK, I_LONG };
struct Item { Kind kind; float x, y, w, h; int id, arg; wstr text; bool on; int v, lo, hi; };
static std::vector<Item> g_items;
static float g_scroll, g_contentH;
static int g_hover = -1, g_dragId, g_dragBar = -1;
static bool g_busyTest;
static const uint32_t SW[] = { 0xFFFFFF, 0xE2E8F0, 0x111827, 0x38BDF8, 0x34D399, 0xFBBF24 };
static HWND g_list;

static float dW() { return min(350.f, vw() - 24); }
static float dX() { return vw() - 12 - dW(); }
static const float HEAD = 58;

static void buildItems() {
    g_items.clear();
    float x = dX() + 17, w = dW() - 34, y = 12 + HEAD + 14 - g_scroll, y0 = y;
    auto add = [&](Kind k, float X, float Y, float WW, float H, int id = 0, int arg = 0, const wstr& t = L"", bool on = false, int v = 0, int lo = 0, int hi = 0) { g_items.push_back({ k, X, Y, WW, H, id, arg, t, on, v, lo, hi }); };
    auto head = [&](const wchar_t* t) { add(K_HEAD, x, y, w, 15, 0, 0, t); y += 15 + 12; };
    auto toggle = [&](const wchar_t* t, int id, int v, float gap) { add(K_TOGGLE, x, y, w, 19, id, 0, t, v); y += 19 + gap; };
    auto slider = [&](const wchar_t* t, int id, int v, int lo, int hi, const wchar_t* unit, float X, float WW) {
        add(K_LABEL, X, y + 1, WW, 17, 0, 0, t);
        add(K_VALUE, X, y + 1, WW, 17, 0, 0, std::to_wstring(v) + unit);
        add(K_SLIDER, X, y + 22, WW, 18, id, 0, L"", false, v, lo, hi);
        y += 42 + 10;
    };
    auto seg = [&](std::initializer_list<const wchar_t*> t, int id, int cur, float X, float Y, float WW, float H) {
        add(K_SEGBOX, X, Y, WW, H + 8);
        float n = (float)t.size(), bw = (WW - 8 - 3 * (n - 1)) / n;
        int i = 0;
        for (auto s : t) { add(K_SEG, X + 4 + i * (bw + 3), Y + 4, bw, H, id, i, s, cur == i); i++; }
    };
    auto grid = [&](int id, int cur) {
        add(K_SEGBOX, x, y, w, 3 * 24 + 2 * 5 + 14);
        for (int i = 0; i < 9; i++) { float bw = (w - 14 - 10) / 3; add(K_POS, x + 7 + (i % 3) * (bw + 5), y + 7 + (i / 3) * 29, bw, 24, id, i, L"", cur == i); }
        y += 96;
    };
    auto detail = [&](const wstr& t, float X, float WW) {
        TextOpt o;
        o.size = 11; o.maxLines = 3;
        float h = textSize(t, WW, o).cy / S;
        add(K_DETAIL, X, y, WW, h, 0, 0, t); y += h;
    };

    head(L"CLOCK");
    add(K_LABEL, x, y, w, 17, 0, 0, L"Font"); y += 23;
    add(K_SELECT, x, y, w, 34, I_FONT, 0, C.font); y += 34 + 12;
    slider(L"Size", I_SIZE, C.size, 48, 240, L"px", x, w); y += 2;
    add(K_LABEL, x, y, w, 17, 0, 0, L"Color"); y += 23;
    add(K_COLOR, x, y, 34, 30, I_COLOR);
    for (int i = 0; i < 6; i++) add(K_SWATCH, x + 44 + i * 29, y + 4, 22, 22, I_SWATCH, i, L"", C.color == SW[i]);
    y += 30 + 12;
    add(K_LABEL, x, y, w, 17, 0, 0, L"Position"); y += 23;
    grid(I_POS, C.pos); y += 12;
    toggle(L"24-Hour Format", I_24H, C.h24, 8);
    toggle(L"Show Seconds", I_SEC, C.seconds, 8);
    toggle(L"Show Date", I_DATE, C.date, 0);
    y += 20;

    head(L"BACKGROUND");
    seg({ L"Dark", L"Light", L"Wallpaper", L"Album Art" }, I_THEME, C.theme, x, y, w, 30); y += 38;
    if (C.theme == WALL) {
        y += 12;
        float py = y;
        size_t panel = g_items.size();
        add(K_PANEL, x, y, w, 0);
        y += 11;
        add(K_BUTTON, x + 11, y + 1, 122, 32, I_PICK, 0, L"Choose Image...");
        seg({ L"Cover", L"Contain" }, I_FIT, C.contain, x + w - 11 - 146, y, 146, 26); y += 34 + 10;
        slider(L"Dim Overlay", I_DIM, C.dim, 0, 85, L"%", x + 11, w - 22);
        slider(L"Blur", I_BLUR, C.blur, 0, 24, L"px", x + 11, w - 22);
        g_items[panel].h = y - py;
    }
    if (C.theme == COVER) {
        y += 12;
        float py = y;
        size_t panel = g_items.size();
        add(K_PANEL, x, y, w, 0);
        y += 11;
        detail(L"Shows the cover of the song that is playing. When nothing is playing, your previous background comes back.", x + 11, w - 22); y += 10;
        slider(L"Dim Overlay", I_CDIM, C.coverDim, 0, 85, L"%", x + 11, w - 22);
        slider(L"Blur", I_CBLUR, C.coverBlur, 0, 24, L"px", x + 11, w - 22);
        g_items[panel].h = y - py;
    }
    y += 20;

    head(L"TIMER, FOCUS AND ALARM");
    slider(L"Sound Volume", I_VOL, C.volume, 0, 100, L"%", x, w);
    slider(L"Focus Time", I_FOCUS, C.focusMin, 5, 90, L" min", x, w);
    slider(L"Break", I_BREAK, C.breakMin, 1, 30, L" min", x, w);
    slider(L"Long Break, After 4 Focus Rounds", I_LONG, C.longMin, 5, 60, L" min", x, w); y += 10;

    bool watch = watching();
    add(K_HEAD, x, y, w, 15, 0, 0, L"MEDIA PLAYER");
    add(K_PILL, x + w - 78, y - 2, 78, 19, 0, 0, !watch ? L"Off" : !g_media.active ? L"No media" : g_media.playing ? L"Playing" : L"Paused", g_media.active); y += 15 + 6;
    detail(!watch ? L"Turned off" : !g_media.active ? L"Play something in Spotify, a browser or another app and it will show up here." :
           g_media.artist.empty() ? g_media.title : g_media.title + L" \x2022 " + g_media.artist, x, w); y += 12;
    add(K_LABEL, x, y, w, 17, 0, 0, L"Show Player"); y += 23;
    seg({ L"Off", L"Auto-hide", L"Always" }, I_MEDIA, C.media, x, y, w, 26); y += 34;
    if (C.media == MP_AUTO) { y += 8; detail(L"Appears when you move the mouse, then hides again.", x, w); }
    if (C.media) {
        y += 12; slider(L"Player Size", I_MSIZE, C.mediaSize, 70, 300, L"%", x, w); y += 2;
        add(K_LABEL, x, y, w, 17, 0, 0, L"Player Position"); y += 23; grid(I_MPOS, C.mediaPos);
    }
    y += 20;

    head(L"AUDIO VISUALIZER");
    seg({ L"Off", L"Bars", L"Wave" }, I_VIS, C.vis, x, y, w, 26); y += 34;
    if (C.vis) {
        y += 8; detail(L"Moves with all the sound on this PC while a song or video is playing.", x, w); y += 12;
        slider(L"Height", I_VISH, C.visHeight, 10, 70, L"%", x, w); y -= 10;
    }
    y += 20;

    wstr st;
    bool ok = notifyStatus(st);
    if (!g_note.empty()) st = g_note;
    add(K_HEAD, x, y, w, 15, 0, 0, L"NOTIFICATIONS");
    add(K_PILL, x + w - 78, y - 2, 78, 19, 0, 0, ok ? L"Active" : L"Unavailable", ok); y += 15 + 6;
    detail(st, x, w); y += 12;
    toggle(L"Show Windows Notifications", I_NOTIF, C.notif, 12);
    add(K_LABEL, x, y, w, 17, 0, 0, L"Corner Position"); y += 23;
    static const wchar_t* CN[] = { L"Top Left", L"Top Right", L"Bottom Left", L"Bottom Right" };
    for (int i = 0; i < 4; i++) add(K_CORNER, x + (i % 2) * ((w - 6) / 2 + 6), y + (i / 2) * 38, (w - 6) / 2, 32, I_CORNER, i, CN[i], C.corner == i);
    y += 70 + 12;
    add(K_LABEL, x, y, w, 17, 0, 0, L"Auto-Dismiss"); y += 23;
    seg({ L"5s", L"8s", L"15s", L"Stay" }, I_DUR, C.duration == 5 ? 0 : C.duration == 8 ? 1 : C.duration == 15 ? 2 : C.duration == 0 ? 3 : -1, x, y, w, 26); y += 34 + 12;
    slider(L"Max Visible", I_MAX, C.maxVisible, 1, 5, L"", x, w); y += 2;
    add(K_BUTTON, x, y, (w - 8) / 2, 32, I_REAL, 0, g_busyTest ? L"Sending..." : L"Real Windows Test");
    add(K_BUTTON, x + (w + 8) / 2, y, (w - 8) / 2, 32, I_LAST, 0, L"Last Windows Notif"); y += 32 + 12;
    add(K_GHOST, x, y, w, 28, I_MOCK, 0, L"Preview UI Card (Mock)"); y += 28 + 20;

    head(L"SCREENSAVER");
    toggle(L"Start in Fullscreen", I_FS, C.startFs, 8);
    toggle(L"Auto-hide Bar on Idle", I_HIDE, C.autohide, 8);
    toggle(L"Keep Screen Awake", I_AWAKE, C.awake, 20);
    add(K_RULE, x, y, w, 1); y += 7;
    add(K_GHOST, x + w / 2 - 65, y, 130, 28, I_RESET, 0, L"Reset to Default"); y += 28 + 20;
    g_contentH = y - y0 + 14;
}

static float bodyH() { return vh() - 24 - HEAD; }
static float maxScroll() { return max(0.f, g_contentH - bodyH()); }
static void invalidateDrawer() { invalidate(dX() - 2, 0, dW() + 14, vh()); }

static bool scrollThumb(float& y, float& h) {
    float m = maxScroll(), b = bodyH();
    if (m <= 0) return false;
    h = max(30.f, b * b / g_contentH);
    y = 12 + HEAD + (b - h) * (g_scroll / m);
    return true;
}

static void drawDrawer(Surf& s) {
    fillRect(s, 0, 0, vw(), vh(), { 0, .25f });
    float X = dX(), DW = dW();
    if (s.cx1 < X * S) return;
    g_scroll = max(0.f, min(maxScroll(), g_scroll));
    buildItems();
    g_scroll = max(0.f, min(maxScroll(), g_scroll));
    roundRect(s, X, 12, DW, vh() - 24, 16, T().surface, T().border);
    TextOpt o;
    o.size = 15; o.weight = 600;
    text(s, L"Settings", X + 17, 12 + 18, 200, fg(), o);
    o.size = 12; o.weight = 400; o.align = AL_RIGHT;
    text(s, L"Version " APP_VERSION, X + DW - 57 - 120, 12 + 20, 120, muted(), o);
    if (g_hover == -2) roundRect(s, X + DW - 47, 26, 30, 30, 8, T().hover);
    icon(s, B_CLOSE, X + DW - 47, 26, fg(g_hover == -2 ? 1 : .72f));
    fillRect(s, X, 12 + HEAD - 1, DW, 1, T().border);

    s.clip(X + 1, 12 + HEAD, DW - 2, bodyH() - 2);
    for (size_t i = 0; i < g_items.size(); i++) {
        Item& it = g_items[i];
        if ((it.y + it.h) * S < s.cy0 || it.y * S > s.cy1) continue;
        bool hov = (int)i == g_hover;
        TextOpt t;
        switch (it.kind) {
        case K_LABEL: text(s, it.text, it.x, it.y, it.w, fg(), t); break;
        case K_HEAD: t.size = 11; t.weight = 700; text(s, it.text, it.x, it.y, it.w, muted(), t); break;
        case K_VALUE: t.size = 11.5f; t.align = AL_RIGHT; text(s, it.text, it.x, it.y, it.w, muted(), t); break;
        case K_DETAIL: t.size = 11; t.maxLines = 3; text(s, it.text, it.x, it.y, it.w, muted(), t); break;
        case K_SELECT: {
            roundRect(s, it.x, it.y, it.w, it.h, 9, T().hover, T().border);
            text(s, it.text, it.x + 11, it.y + 8.5f, it.w - 40, fg(), t);
            float a = it.x + it.w - 20, b = it.y + 15, q[] = { a, b, a + 4, b + 4, a + 8, b };
            line(s, q, 3, false, 1.4f, muted());
            break;
        }
        case K_SLIDER: {
            float r = 7, tw = it.w - 2 * r, p = (float)(it.v - it.lo) / (it.hi - it.lo), cy = it.y + 9;
            roundRect(s, it.x, cy - 2, it.w, 4, 2, { T().fg, .20f });
            roundRect(s, it.x, cy - 2, r + tw * p, 4, 2, ACCENT);
            circle(s, it.x + r + tw * p, cy, hov || g_dragId == it.id ? 8 : 7, 0, ACCENT);
            break;
        }
        case K_COLOR: roundRect(s, it.x, it.y, it.w, it.h, 8, { 0, 0 }, T().border); roundRect(s, it.x + 4, it.y + 4, it.w - 8, it.h - 8, 5, { C.color, 1 }, T().border); break;
        case K_SWATCH: {
            float R = it.on || hov ? 12.4f : 11;
            circle(s, it.x + 11, it.y + 11, R, 0, { SW[it.arg], 1 });
            circle(s, it.x + 11, it.y + 11, R - 1, 2, it.on ? ACCENT : T().border);
            break;
        }
        case K_SEGBOX: case K_PANEL: roundRect(s, it.x, it.y, it.w, it.h, 10, { T().hover.rgb, it.kind == K_PANEL ? T().hover.a * .5f : T().hover.a * .7f }, T().border); break;
        case K_POS:
            if (it.on || hov) roundRect(s, it.x, it.y, it.w, it.h, 6, it.on ? ACCENT : T().hover);
            circle(s, it.x + it.w / 2, it.y + it.h / 2, 3, 0, it.on ? Col{ 0xFFFFFF, 1 } : muted());
            break;
        case K_CORNER: case K_SEG:
            if (it.kind == K_CORNER) roundRect(s, it.x, it.y, it.w, it.h, 8, it.on ? ACCENT : hov ? T().hover : Col{ 0, 0 }, it.on ? Col{ 0, 0 } : T().border);
            else if (it.on || hov) roundRect(s, it.x, it.y, it.w, it.h, 7, it.on ? ACCENT : T().hover);
            t.size = 12; t.weight = it.on ? 600 : 500; t.align = AL_CENTER;
            text(s, it.text, it.x, it.y + it.h / 2 - 8.2f, it.w, it.on ? INK : hov ? fg() : muted(), t);
            break;
        case K_TOGGLE:
            text(s, it.text, it.x, it.y + 1, it.w - 44, fg(), t);
            roundRect(s, it.x + it.w - 34, it.y, 34, 19, 9.5f, it.on ? ACCENT : Col{ T().fg, .18f });
            circle(s, it.x + it.w - 34 + (it.on ? 24.5f : 9.5f), it.y + 9.5f, 6.5f, 0, { 0xFFFFFF, 1 });
            break;
        case K_BUTTON:
            roundRect(s, it.x, it.y, it.w, it.h, 8, hov ? Col{ T().hover.rgb, T().hover.a * 1.6f } : T().hover, T().border);
            t.size = 12; t.weight = 500; t.align = AL_CENTER;
            text(s, it.text, it.x, it.y + 7.8f, it.w, fg(), t);
            break;
        case K_GHOST:
            if (hov) roundRect(s, it.x, it.y, it.w, it.h, 8, T().hover);
            t.size = 12; t.align = AL_CENTER;
            text(s, it.text, it.x, it.y + 5.8f, it.w, hov ? fg() : muted(), t);
            break;
        case K_PILL: {
            uint32_t c = it.on ? (look() == LIGHT ? 0x059669 : 0x34D399) : (look() == LIGHT ? 0xB45309 : 0xFBBF24);
            t.size = 10.5f; t.weight = 600; t.align = AL_CENTER;
            float w = textSize(it.text, 78, t).cx / S + 18;
            roundRect(s, it.x + it.w - w, it.y, w, it.h, 9.5f, { c, .16f });
            text(s, it.text, it.x + it.w - w, it.y + 2.3f, w, { c, 1 }, t);
            break;
        }
        case K_RULE: fillRect(s, it.x, it.y, it.w, 1, T().border); break;
        }
    }
    float ty, th;
    if (scrollThumb(ty, th)) roundRect(s, X + DW - 8, ty + 2, 4, th - 6, 2, { T().fg, g_dragBar >= 0 ? .4f : .22f });
    s.unclip();
}

// ================================================================ painting
static void paint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(W, &ps);
    RECT r = ps.rcPaint;
    Surf s;
    if (r.right > r.left && r.bottom > r.top) s.alloc(r.left, r.top, r.right - r.left, r.bottom - r.top);
    if (s.p) {
        uint32_t bg = 0xFF000000 | T().bg;
        for (size_t i = 0, n = (size_t)s.w * s.h; i < n; i++) s.p[i] = bg;
        if (g_wall.p) {
            if (g_wall.w == cw && g_wall.h == ch) blit(s, g_wall, 0, 0, 1, !(C.theme == WALL && C.contain));
            else  // while resizing: quick stretch, sharpened once the size settles
                for (int y = s.cy0; y < s.cy1; y++) for (int x = s.cx0; x < s.cx1; x++)
                    s.p[(size_t)(y - s.y) * s.w + x - s.x] = 0xFF000000 | g_wall.p[(size_t)min(g_wall.h - 1, y * g_wall.h / max(1, ch)) * g_wall.w + min(g_wall.w - 1, x * g_wall.w / max(1, cw))];
            int dim = g_coverOn ? C.coverDim : C.dim;
            if (dim) fillRect(s, s.x / S - 1, s.y / S - 1, s.w / S + 2, s.h / S + 2, { 0, dim / 100.f });
        }
        drawVis(s);
        blit(s, K.img, K.x, K.y, 1);
        drawTools(s);
        drawPlayer(s);
        drawBar(s);
        ULONGLONG now = GetTickCount64();
        for (auto c : g_cards) {
            float a = min(1.f, (now - c->born) / 260.f), e = 1 - (1 - a) * (1 - a) * (1 - a), dy = (1 - e) * 10;
            if (c->leaving) e *= max(0.f, 1 - (now - c->leaving) / 190.f);
            blit(s, c->img, (int)roundf((cardX() - SH) * S), (int)roundf((c->y - SH + dy) * S), e);
        }
        if (g_drawer) drawDrawer(s);
        BITMAPINFO bi = {};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), s.w, -s.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
        SetDIBitsToDevice(dc, r.left, r.top, s.w, s.h, 0, 0, 0, s.h, s.p, &bi, DIB_RGB_COLORS);
        s.release();
    }
    EndPaint(W, &ps);
}

// ================================================================ behaviour
static void applyAwake() {  // a timer or alarm keeps the PC awake, but lets the screen turn off
    SetThreadExecutionState(ES_CONTINUOUS | (C.awake ? ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : toolCounting() ? ES_SYSTEM_REQUIRED : 0));
}

static void applyFrame() {
    BOOL dark = look() != LIGHT;
    auto set = SYS("dwmapi.dll", DwmSetWindowAttribute);
    if (set) set(W, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
}

static void refresh(bool wall) {  // after any settings change
    if (wall) { buildWall(); applyFrame(); }
    updateClock(true);
    layoutPlayer(true, false);
    scheduleClock();
    invalidateAll();
}

static void wake() {
    if (g_idle) { g_idle = false; startAnim(); SetCursor(LoadCursorW(0, IDC_ARROW)); }
    if ((C.autohide || C.media == MP_AUTO) && !g_drawer) SetTimer(W, TM_IDLE, 3000, 0); else KillTimer(W, TM_IDLE);
}

static void closeList() { if (g_list) { HWND l = g_list; g_list = 0; DestroyWindow(l); } }

static void setDrawer(bool on) {
    closeList();
    g_drawer = on; g_hover = -1; g_dragId = 0; g_scroll = on ? 0 : g_scroll; g_note.clear();
    if (!on) std::vector<Item>().swap(g_items);
    wake();
    if (on && g_bar < 1) startAnim();
    invalidateAll();
}

static void setFullscreen(bool on) {
    if (on == g_fs) return;
    closeList();
    if (on) {
        GetWindowPlacement(W, &g_wp);
        MONITORINFO mi = { sizeof mi };
        GetMonitorInfoW(MonitorFromWindow(W, MONITOR_DEFAULTTONEAREST), &mi);
        g_fs = true;
        SetWindowLongPtrW(W, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN);
        SetWindowPos(W, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        g_fs = false;
        SetWindowLongPtrW(W, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN);
        SetWindowPlacement(W, &g_wp);
        SetWindowPos(W, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    }
    g_hoverBtn = -1;
    invalidateAll();
}

static bool pickWallpaper() {
    wchar_t f[1024] = L"";
    OPENFILENAMEW o = {};
    o.lStructSize = sizeof o; o.hwndOwner = W; o.lpstrFile = f; o.nMaxFile = 1024;
    o.lpstrFilter = L"Images\0*.png;*.jpg;*.jpeg;*.webp;*.gif;*.bmp\0"; o.lpstrTitle = L"Choose Wallpaper Image";
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_EXPLORER;
    auto open = SYS("comdlg32.dll", GetOpenFileNameW);
    if (!open || !open(&o)) return false;
    copyWallpaper(f);
    return true;
}

static void applyMedia() {
    if (watching()) mediaStart(W);
    else { mediaStop(); g_media = Media(); }
    visSync();
    updateControls();
    wake();
    startAnim();
}

static void onMedia(Media& m) {
    if (!watching()) return;  // sent just before it was turned off
    bool cover = m.cover != g_media.cover, song = cover || m.title != g_media.title || m.artist != g_media.artist, state = song || m.active != g_media.active || m.playing != g_media.playing;
    int was = look();
    std::swap(g_media, m);
    if (cover && C.theme == COVER) {
        buildWall();
        if (look() != was) { applyFrame(); clearCards(); }
        updateClock(true);
        invalidateAll();
    }
    if (song) { g_seek = -1; layoutPlayer(true, cover); }
    updateControls();
    if (!state) return;  // only the position moved
    visSync();
    startAnim();
    if (g_drawer) invalidateDrawer();
}

static void setTheme(int t) {
    if (t == WALL && !exists(C.wallpaper) && !pickWallpaper()) return;
    if (t == COVER) { if (C.theme != COVER) C.base = C.theme; }
    else if (t == LIGHT && C.color == 0xFFFFFF) C.color = 0x111827;
    else if (t != LIGHT && C.color == 0x111827) C.color = 0xFFFFFF;
    C.theme = t;
    clearCards();
    saveConfig();
    applyMedia();
    refresh(true);
}

static void applyNotif() {
    if (C.notif) notifyStart(W); else { notifyStop(); clearCards(); }
    invalidateAll();
}

static void note(const wchar_t* s) { g_note = s; SetTimer(W, TM_NOTE, 5000, 0); if (g_drawer) invalidateDrawer(); }

// Shows a genuine Windows notification from this app; its tray icon is gone again after a while.
static bool g_tray;
static bool balloon(const wchar_t* title, const wchar_t* body, UINT stay) {
    auto notify = SYS("shell32.dll", Shell_NotifyIconW);
    if (!notify) return false;
    NOTIFYICONDATAW n = {};
    n.cbSize = sizeof n; n.hWnd = W; n.uID = 1; n.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE; n.uCallbackMessage = WM_APP_TRAY;
    n.hIcon = LoadIconW(GetModuleHandleW(0), MAKEINTRESOURCEW(1));
    lstrcpyW(n.szTip, L"Portable Desktop");
    if (!g_tray) notify(NIM_ADD, &n);
    n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_INFO;
    lstrcpynW(n.szInfoTitle, title, 64);
    lstrcpynW(n.szInfo, body, 256);
    notify(NIM_MODIFY, &n);
    g_tray = true;
    SetTimer(W, TM_TRAY, stay, 0);
    return true;
}
static void realTest() {  // proves that the whole path of the notification cards works
    if (g_busyTest) return;
    if (!C.notif) { note(L"Turn on \"Show Windows Notifications\" first."); return; }
    g_busyTest = balloon(L"Portable Desktop Test", L"Real Windows notification test", 6000);
}

static void removeTray() {
    KillTimer(W, TM_TRAY);
    if (!g_tray) return;
    g_tray = false;
    NOTIFYICONDATAW n = {};
    n.cbSize = sizeof n; n.hWnd = W; n.uID = 1;
    SYS("shell32.dll", Shell_NotifyIconW)(NIM_DELETE, &n);
    g_busyTest = false;
    if (g_drawer) invalidateDrawer();
}

static void mockToast() {
    static int i;
    static const struct { const wchar_t *app; uint32_t c; const wchar_t *t, *b; } M[] = {
        { L"WhatsApp", 0x25D366, L"Emma Carter", L"Are we still on for the 9 PM meeting?" },
        { L"Discord", 0x5865F2, L"#general \x2022 Alex", L"The build is done, please take a look!" },
        { L"Telegram", 0x2AABEE, L"Sarah", L"I just sent you the design files." },
    };
    if (!C.notif) { note(L"Turn on \"Show Windows Notifications\" first."); return; }
    auto& m = M[i++ % 3];
    Toast t;
    t.app = m.app; t.accent = m.c; t.title = m.t; t.body = m.b;
    GetSystemTimeAsFileTime(&t.time);
    showToast(t);
}

// ---------------------------------------------------------------- timer, stopwatch, focus timer and alarm
static void toolRefresh() {  // after anything about the tools changed
    UINT w = toolWait();
    if (w) SetTimer(W, TM_TOOL, w + 5, 0); else KillTimer(W, TM_TOOL);
    applyAwake();
    if (IsIconic(W)) return;
    updateClock(true);
    scheduleClock();
    invalidate(0, 0, vw(), 46);
}
static void hush() {  // sound, notification and flashing end; the message on screen stays until it is answered
    KillTimer(W, TM_HUSH);
    toolSound(false, 0);
    FLASHWINFO f = { sizeof f, W, FLASHW_STOP, 0, 0 };
    FlashWindowEx(&f);
    if (!g_busyTest) removeTray();
}
static void toolDo(int act, int arg) {
    bool rang = g_ringing != 0;
    toolAct(g_view, act, arg);
    if (rang) hush();
    if (act == A_LAP) g_lapTop = 0;
    saveConfig();
    toolRefresh();
}
static void setView(int v) {
    if (v == g_view) return;
    if (g_ringing) toolDo(A_STOP, 0);
    toolLeave();
    g_view = v; g_hoverTool = -1; g_lapTop = 0;
    toolRefresh();
}
static void checkTools() {
    int v = 0;
    while (int d = toolDue()) {
        if (d < 0) { saveConfig(); continue; }
        v = d;
        if (g_drawer) setDrawer(false);
        if (g_ringing && g_ringing != v) toolAct(g_ringing, A_STOP, 0);
        toolLeave();
        g_view = g_ringing = v; g_hoverTool = -1;
    }
    if (v) {
        saveConfig();
        toolSound(true, C.volume);
        SetTimer(W, TM_HUSH, 120000, 0);
        if (GetForegroundWindow() != W) {
            wstr big, sub;
            toolText(v, C.h24, big, sub);
            FLASHWINFO f = { sizeof f, W, FLASHW_TRAY | FLASHW_TIMERNOFG, 0, 0 };
            FlashWindowEx(&f);
            balloon(v == V_ALARM ? (L"Alarm " + big).c_str() : TABS[v], sub.c_str(), 115000);
        }
    }
    toolRefresh();
}

// ---------------------------------------------------------------- font list (created only while open)
static WNDPROC g_listProc;
static LRESULT CALLBACK listProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE)) { PostMessageW(W, WM_APP_CLOSELIST, 0, 0); return 0; }
    if (m == WM_KILLFOCUS) PostMessageW(W, WM_APP_CLOSELIST, 0, 0);
    if (m == WM_LBUTTONUP) { LRESULT r = CallWindowProcW(g_listProc, h, m, w, l); PostMessageW(W, WM_APP_CLOSELIST, 0, 0); return r; }
    return CallWindowProcW(g_listProc, h, m, w, l);
}

static void openFonts(const Item& it) {
    closeList();
    std::vector<wstr> f;
    IDWriteFontCollection* col = 0;
    if (SUCCEEDED(dw()->GetSystemFontCollection(&col, FALSE)) && col) {
        for (UINT32 i = 0, n = col->GetFontFamilyCount(); i < n; i++) {
            IDWriteFontFamily* fam = 0; IDWriteLocalizedStrings* s = 0;
            if (FAILED(col->GetFontFamily(i, &fam)) || !fam) continue;
            if (SUCCEEDED(fam->GetFamilyNames(&s)) && s) {
                UINT32 k = 0; BOOL ex = FALSE; wchar_t b[128];
                s->FindLocaleName(L"en-us", &k, &ex);
                if (SUCCEEDED(s->GetString(ex ? k : 0, b, 128)) && b[0] != '@') f.push_back(b);
                s->Release();
            }
            fam->Release();
        }
        col->Release();
    }
    POINT p = { (int)(it.x * S), (int)((it.y + it.h + 4) * S) };
    ClientToScreen(W, &p);
    int h = (int)(min(300.f, max(120.f, vh() - it.y - it.h - 20)) * S);
    g_list = CreateWindowExW(WS_EX_TOOLWINDOW, L"LISTBOX", 0, WS_POPUP | WS_BORDER | WS_VSCROLL | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_SORT | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                             p.x, p.y, (int)(it.w * S), h, W, 0, GetModuleHandleW(0), 0);
    if (!g_list) return;
    g_listProc = (WNDPROC)SetWindowLongPtrW(g_list, GWLP_WNDPROC, (LONG_PTR)listProc);
    SendMessageW(g_list, LB_SETITEMHEIGHT, 0, (int)(28 * S));
    if (look() != LIGHT) { auto th = (HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR))sysProc(L"uxtheme.dll", "SetWindowTheme"); if (th) th(g_list, L"DarkMode_Explorer", 0); }
    for (auto& s : f) SendMessageW(g_list, LB_ADDSTRING, 0, (LPARAM)s.c_str());
    int cur = (int)SendMessageW(g_list, LB_FINDSTRINGEXACT, -1, (LPARAM)C.font.c_str());
    if (cur >= 0) { SendMessageW(g_list, LB_SETCURSEL, cur, 0); SendMessageW(g_list, LB_SETTOPINDEX, max(0, cur - 3), 0); }
    ShowWindow(g_list, SW_SHOW);
    SetFocus(g_list);
}

static void drawFontItem(DRAWITEMSTRUCT* d) {
    if (d->itemID == (UINT)-1) return;
    wchar_t s[256] = L"";
    if (SendMessageW(d->hwndItem, LB_GETTEXTLEN, d->itemID, 0) < 256) SendMessageW(d->hwndItem, LB_GETTEXT, d->itemID, (LPARAM)s);
    bool sel = d->itemState & ODS_SELECTED;
    auto rgb = [](uint32_t c) { return RGB(c >> 16, (c >> 8) & 255, c & 255); };
    HBRUSH b = CreateSolidBrush(rgb(sel ? 0x38BDF8 : look() == LIGHT ? 0xFFFFFF : 0x18181B));
    FillRect(d->hDC, &d->rcItem, b);
    DeleteObject(b);
    HFONT f = CreateFontW(-(int)(14 * S), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, s);
    TEXTMETRICW tm;
    HGDIOBJ old = SelectObject(d->hDC, f);
    GetTextMetricsW(d->hDC, &tm);
    if (tm.tmCharSet == SYMBOL_CHARSET) {  // symbol fonts would show their own name as pictures
        SelectObject(d->hDC, old); DeleteObject(f);
        f = CreateFontW(-(int)(14 * S), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
        old = SelectObject(d->hDC, f);
    }
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, rgb(sel ? 0x0B1120 : T().fg));
    RECT r = d->rcItem;
    r.left += (int)(10 * S);
    DrawTextW(d->hDC, s, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(d->hDC, old);
    DeleteObject(f);
}

// ---------------------------------------------------------------- settings actions
static void slideTo(const Item& it, float mx, bool done) {
    float p = max(0.f, min(1.f, (mx - it.x - 7) / (it.w - 14)));
    int v = it.lo + (int)roundf(p * (it.hi - it.lo));
    if (it.id == I_SIZE) v &= ~1;
    int* t = it.id == I_SIZE ? &C.size : it.id == I_DIM ? &C.dim : it.id == I_BLUR ? &C.blur : it.id == I_CDIM ? &C.coverDim : it.id == I_CBLUR ? &C.coverBlur : it.id == I_MSIZE ? &C.mediaSize : it.id == I_VISH ? &C.visHeight :
             it.id == I_VOL ? &C.volume : it.id == I_FOCUS ? &C.focusMin : it.id == I_BREAK ? &C.breakMin : it.id == I_LONG ? &C.longMin : &C.maxVisible;
    bool ch_ = *t != v;
    *t = v;
    if (ch_ && it.id == I_SIZE) updateClock(true);
    if (ch_ && it.id == I_MSIZE) layoutPlayer(false, false);
    if (ch_ && (it.id == I_VISH || it.id == I_DIM || it.id == I_CDIM)) invalidateAll();
    if (ch_ && (it.id == I_FOCUS || it.id == I_BREAK || it.id == I_LONG)) { toolLengths(C.focusMin, C.breakMin, C.longMin); if (g_view == V_FOCUS) updateClock(true); }
    if (done && it.id == I_VOL) toolSound(true, C.volume, false);  // hear how loud it is
    if (done) { saveConfig(); if (it.id == I_BLUR || it.id == I_CBLUR) { buildWall(); invalidateAll(); } }
    invalidateDrawer();
}

static void act(Item it) {  // by value: the list is rebuilt while handling
    switch (it.id) {
    case I_FONT: openFonts(it); return;
    case I_COLOR: {
        static COLORREF cust[16];
        CHOOSECOLORW c = {};
        c.lStructSize = sizeof c; c.hwndOwner = W; c.lpCustColors = cust; c.Flags = CC_FULLOPEN | CC_RGBINIT;
        c.rgbResult = RGB(C.color >> 16, (C.color >> 8) & 255, C.color & 255);
        auto choose = SYS("comdlg32.dll", ChooseColorW);
        if (!choose || !choose(&c)) return;
        C.color = (GetRValue(c.rgbResult) << 16) | (GetGValue(c.rgbResult) << 8) | GetBValue(c.rgbResult);
        break;
    }
    case I_SWATCH: C.color = SW[it.arg]; break;
    case I_POS: C.pos = it.arg; break;
    case I_24H: C.h24 ^= 1; break;
    case I_SEC: C.seconds ^= 1; break;
    case I_DATE: C.date ^= 1; break;
    case I_THEME: setTheme(it.arg); return;
    case I_PICK: if (pickWallpaper()) setTheme(WALL); return;
    case I_FIT: C.contain = it.arg; saveConfig(); refresh(true); return;
    case I_NOTIF: C.notif ^= 1; saveConfig(); applyNotif(); return;
    case I_CORNER: C.corner = it.arg; clearCards(); break;
    case I_DUR: { static const int D[] = { 5, 8, 15, 0 }; C.duration = D[it.arg]; break; }
    case I_REAL: realTest(); invalidateDrawer(); return;
    case I_LAST: if (C.notif) notifyLatest(); else note(L"Turn on \"Show Windows Notifications\" first."); return;
    case I_MOCK: mockToast(); return;
    case I_MEDIA: C.media = it.arg; applyMedia(); break;
    case I_VIS: C.vis = it.arg; applyMedia(); break;
    case I_MPOS: C.mediaPos = it.arg; break;
    case I_FS: C.startFs ^= 1; break;
    case I_HIDE: C.autohide ^= 1; break;
    case I_AWAKE: C.awake ^= 1; applyAwake(); break;
    case I_RESET: C = Config(); toolLengths(C.focusMin, C.breakMin, C.longMin); clearCards(); applyAwake(); applyNotif(); applyMedia(); saveConfig(); refresh(true); return;
    default: return;
    }
    saveConfig();
    refresh(false);
}

static bool clickable(Kind k) { return k == K_SELECT || k == K_SLIDER || k == K_COLOR || k == K_SWATCH || k == K_POS || k == K_CORNER || k == K_SEG || k == K_TOGGLE || k == K_BUTTON || k == K_GHOST; }
static int hitItem(float x, float y) {
    if (x >= dX() + dW() - 47 && x < dX() + dW() - 17 && y >= 26 && y < 56) return -2;
    if (y < 12 + HEAD || y > vh() - 14) return -1;
    for (size_t i = 0; i < g_items.size(); i++) {
        auto& it = g_items[i];
        if (clickable(it.kind) && x >= it.x && x < it.x + it.w && y >= it.y && y < it.y + it.h) return (int)i;
    }
    return -1;
}
static int hitBtn(float x, float y) {
    float bx;
    if (y < 8 || y >= 38) return -1;
    for (int b = 0; b < B_COUNT; b++) if (btnRect(b, bx) && x >= bx && x < bx + 30) return b;
    float w;
    for (int v = 0; v < V_COUNT; v++) if (tabRect(v, bx, w) && x >= bx && x < bx + w) return B_TAB + v;
    return -1;
}
static Card* hitCard(float x, float y) {
    for (auto c : g_cards) if (!c->leaving && x >= cardX() && x < cardX() + c->w && y >= c->y && y < c->y + c->h) return c;
    return 0;
}

static void onMove(float x, float y) {
    static float lx = -1, ly = -1;
    if (x == lx && y == ly) return;  // Windows also sends "moves" when nothing moved
    lx = x; ly = y;
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (g_idle || now - last > 250) { last = now; wake(); }
    if (g_dragId) { for (auto& it : g_items) if (it.kind == K_SLIDER && it.id == g_dragId) { slideTo(Item(it), x, false); break; } return; }
    if (g_dragBar >= 0) {
        float ty, th;
        if (scrollThumb(ty, th)) { g_scroll = max(0.f, min(maxScroll(), (y - g_dragBar - 12 - HEAD) / (bodyH() - th) * maxScroll())); invalidateDrawer(); }
        return;
    }
    if (g_seek >= 0) { seekTo(x); return; }
    if (g_drawer) {
        int h = hitItem(x, y);
        if (h != g_hover) { g_hover = h; invalidateDrawer(); }
        return;
    }
    int b = hitBtn(x, y);
    if (b != g_hoverBtn) { g_hoverBtn = b; invalidate(0, 0, vw(), 46); }
    int t = hitCard(x, y) ? -1 : hitTool(x, y);
    if (t != g_hoverTool) { g_hoverTool = t; invalidateTools(); }
    int p = t >= 0 || hitCard(x, y) ? -1 : hitPlayer(x, y);
    if (p != g_hoverPl) { g_hoverPl = p; updateControls(); }
}

static void onDown(float x, float y) {
    wake();
    if (g_list) { closeList(); return; }
    if (g_drawer) {
        if (x < dX() || y < 12 || y > vh() - 12 || x > dX() + dW()) { setDrawer(false); return; }
        float ty, th;
        if (x > dX() + dW() - 12 && scrollThumb(ty, th) && y >= ty && y <= ty + th) { g_dragBar = (int)(y - ty); SetCapture(W); return; }
        int h = hitItem(x, y);
        if (h == -2) { setDrawer(false); return; }
        if (h < 0) return;
        if (g_items[h].kind == K_SLIDER) { g_dragId = g_items[h].id; SetCapture(W); slideTo(Item(g_items[h]), x, false); return; }
        act(g_items[h]);
        return;
    }
    int btn = hitBtn(x, y);
    if (btn >= B_TAB) { setView(btn - B_TAB); return; }
    switch (btn) {
    case B_FULL: setFullscreen(!g_fs); return;
    case B_THEME: setTheme(C.theme == LIGHT ? DARK : LIGHT); return;
    case B_SET: setDrawer(true); return;
    case B_MIN: ShowWindow(W, SW_MINIMIZE); return;
    case B_MAX: g_hoverBtn = -1; ShowWindow(W, IsZoomed(W) ? SW_RESTORE : SW_MAXIMIZE); return;
    case B_CLOSE: DestroyWindow(W); return;
    }
    if (Card* c = hitCard(x, y)) { dismiss(c); return; }
    int t = hitTool(x, y);
    if (t >= 0) { ToolBtn b = g_btns[t].b; toolDo(b.act, b.arg); g_hoverTool = hitTool(x, y); invalidateTools(); return; }
    int p = hitPlayer(x, y);
    if (p == PB_COVER) setTheme(C.theme == COVER ? C.base : COVER);
    else if (p == PB_SEEK) { SetCapture(W); seekTo(x); }
    else if (p >= 0) mediaCommand(p);
}

static void onResize() {
    RECT r = {};
    GetClientRect(W, &r);
    cw = r.right; ch = r.bottom;
    if (cw < 1 || ch < 1) return;
    if (!g_sizing) buildWall();
    for (size_t i = 0; i < g_cards.size(); i++) g_cards[i]->y = cardTarget(i);
    if (g_drawer) { buildItems(); g_scroll = max(0.f, min(maxScroll(), g_scroll)); }
    updateClock(true);
    layoutPlayer(false, false);
    visSync();
    invalidateAll();
}

static void trace(const char* s);
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCCREATE: W = h; break;  // messages can arrive before CreateWindowEx returns
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_SIZE:
        if (w == SIZE_MINIMIZED) { KillTimer(h, TM_CLOCK); clearCards(); closeList(); g_wall.release(); visSync(); updateControls(); return 0; }
        onResize();
        scheduleClock();
        return 0;
    case WM_ENTERSIZEMOVE: g_sizing = true; closeList(); return 0;
    case WM_EXITSIZEMOVE: g_sizing = false; if (g_wall.p && (g_wall.w != cw || g_wall.h != ch)) { buildWall(); invalidateAll(); } return 0;
    case WM_GETMINMAXINFO: if (!g_fs) { ((MINMAXINFO*)l)->ptMinTrackSize.x = (int)(640 * S); ((MINMAXINFO*)l)->ptMinTrackSize.y = (int)(420 * S); } return 0;
    case WM_NCCALCSIZE:  // no title bar: the client area reaches the top edge
        if (w) {
            if (g_fs) return 0;
            auto p = (NCCALCSIZE_PARAMS*)l;
            LONG top = p->rgrc[0].top;
            DefWindowProcW(h, m, w, l);
            p->rgrc[0].top = top + (IsZoomed(h) ? GetSystemMetricsForDpi(SM_CYSIZEFRAME, GetDpiForWindow(h)) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, GetDpiForWindow(h)) : 0);
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        LRESULT r = DefWindowProcW(h, m, w, l);
        if (r != HTCLIENT || g_fs || g_drawer) return r;
        POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(h, &p);
        if (p.y < 6 * S && !IsZoomed(h)) return p.x < 12 * S ? HTTOPLEFT : p.x > cw - 12 * S ? HTTOPRIGHT : HTTOP;
        if (p.y < 46 * S && hitBtn(p.x / S, p.y / S) < 0) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_NCMOUSEMOVE: {
        POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(h, &p);
        onMove(p.x / S, p.y / S);
        break;
    }
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        onMove(GET_X_LPARAM(l) / S, GET_Y_LPARAM(l) / S);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_hoverBtn >= 0) { g_hoverBtn = -1; invalidate(0, 0, vw(), 46); }
        if (g_hoverPl >= 0) { g_hoverPl = -1; updateControls(); }
        if (g_hoverTool >= 0) { g_hoverTool = -1; invalidateTools(); }
        if (g_drawer && g_hover != -1 && !g_dragId) { g_hover = -1; invalidateDrawer(); }
        return 0;
    case WM_LBUTTONDOWN: onDown(GET_X_LPARAM(l) / S, GET_Y_LPARAM(l) / S); return 0;
    case WM_LBUTTONUP:
        if (g_seek >= 0) { endSeek(true); ReleaseCapture(); }
        if (g_dragId) { for (auto& it : g_items) if (it.kind == K_SLIDER && it.id == g_dragId) { slideTo(Item(it), GET_X_LPARAM(l) / S, true); break; } }
        if (g_dragId || g_dragBar >= 0) { g_dragId = 0; g_dragBar = -1; ReleaseCapture(); invalidateDrawer(); }
        return 0;
    case WM_CAPTURECHANGED: endSeek(false); if (g_dragId || g_dragBar >= 0) { g_dragId = 0; g_dragBar = -1; saveConfig(); } return 0;
    case WM_MOUSEWHEEL:
        wake();
        if (g_drawer) { closeList(); g_scroll = max(0.f, min(maxScroll(), g_scroll - GET_WHEEL_DELTA_WPARAM(w) * .6f)); invalidateDrawer(); }
        else if (g_view == V_STOPWATCH && g_lapBox.h > 0) { g_lapTop = max(0, min((int)toolLaps().size() - (int)(g_lapBox.h / LAPH), g_lapTop + (GET_WHEEL_DELTA_WPARAM(w) < 0 ? 1 : -1))); invalidateTools(); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT || LOWORD(l) == HTCAPTION) {
            if (g_idle && C.autohide) { SetCursor(0); return TRUE; }
            POINT p;
            GetCursorPos(&p); ScreenToClient(h, &p);
            float x = p.x / S, y = p.y / S;
            bool hand = g_drawer ? hitItem(x, y) != -1 : hitBtn(x, y) >= 0 || hitCard(x, y) || hitTool(x, y) >= 0 || hitPlayer(x, y) >= 0;
            SetCursor(LoadCursorW(0, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_KEYDOWN:
        wake();
        if (w == VK_F11) setFullscreen(!g_fs);
        else if (g_ringing && w == VK_ESCAPE) toolDo(A_STOP, 0);
        else if (g_view && !g_drawer && w != VK_ESCAPE && !((l & (1 << 30)) && w != VK_BACK) && !(GetKeyState(VK_CONTROL) & 0x8000)) {
            size_t laps = toolLaps().size();
            bool rang = g_ringing != 0;
            if (toolKey(g_view, w)) { if (rang) hush(); if (toolLaps().size() != laps) g_lapTop = 0; saveConfig(); toolRefresh(); }
            else if (g_media.active && (w == VK_LEFT || w == VK_RIGHT) && playerCan(w == VK_LEFT ? MC_PREV : MC_NEXT)) mediaCommand(w == VK_LEFT ? MC_PREV : MC_NEXT);
        }
        else if (w == VK_ESCAPE) { if (g_drawer) setDrawer(false); else if (g_fs) setFullscreen(false); }
        else if (g_media.active && !(l & (1 << 30)) && (w == VK_SPACE || w == VK_LEFT || w == VK_RIGHT)) {  // not while a key is held down
            int c = w == VK_SPACE ? MC_TOGGLE : w == VK_LEFT ? MC_PREV : MC_NEXT;
            if (playerCan(c)) mediaCommand(c);
        }
        return 0;
    case WM_TIMER:
        switch (w) {
        case TM_CLOCK: scheduleClock(); break;
        case TM_ANIM: animTick(); break;
        case TM_POS: updateControls(); break;
        case TM_VIS: visTick(); break;
        case TM_IDLE:
            KillTimer(h, TM_IDLE);
            if ((C.autohide || C.media == MP_AUTO) && !g_drawer && !g_idle) {
                g_idle = true; g_hoverBtn = -1; startAnim();
                POINT p; GetCursorPos(&p);
                if (C.autohide && WindowFromPoint(p) == h) SetCursor(0);
            }
            break;
        case TM_EXPIRE: {
            ULONGLONG now = GetTickCount64();
            for (auto c : g_cards) if (c->expire && now >= c->expire) dismiss(c);
            armExpiry();
            break;
        }
        case TM_TRAY: removeTray(); break;
        case TM_TOOL: checkTools(); break;
        case TM_HUSH: hush(); break;
        case TM_OK: KillTimer(h, TM_OK); trace(0); break;
        case TM_NOTIF: KillTimer(h, TM_NOTIF); if (C.notif) notifyStart(h); applyMedia(); break;
        case TM_NOTE: KillTimer(h, TM_NOTE); g_note.clear(); if (g_drawer) invalidateDrawer(); break;
        }
        return 0;
    case WM_TIMECHANGE: case WM_POWERBROADCAST: checkTools(); if (m == WM_TIMECHANGE) { toolClockChanged(); toolRefresh(); } break;
    case WM_DISPLAYCHANGE:
        if (g_fs) {
            MONITORINFO mi = { sizeof mi };
            GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
            SetWindowPos(h, 0, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        break;
    case WM_DPICHANGED: {
        S = HIWORD(w) / 96.f;
        clearCards();
        auto r = (RECT*)l;
        if (!g_fs) SetWindowPos(h, 0, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        onResize();
        return 0;
    }
    case WM_DRAWITEM: drawFontItem((DRAWITEMSTRUCT*)l); return TRUE;
    case WM_CTLCOLORLISTBOX: {
        static HBRUSH d = CreateSolidBrush(RGB(0x18, 0x18, 0x1B));
        return (LRESULT)(look() == LIGHT ? (HBRUSH)GetStockObject(WHITE_BRUSH) : d);
    }
    case WM_COMMAND:
        if ((HWND)l == g_list && g_list && HIWORD(w) == LBN_SELCHANGE) {
            wchar_t b[256] = L"";
            int i = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0);
            if (i >= 0 && SendMessageW(g_list, LB_GETTEXTLEN, i, 0) < 256) {
                SendMessageW(g_list, LB_GETTEXT, i, (LPARAM)b);
                C.font = b;
                saveConfig();
                updateClock(true);
                invalidateDrawer();
            }
        }
        return 0;
    case WM_APP_CLOSELIST: closeList(); return 0;
    case WM_APP_TRAY:
        if (l == NIN_BALLOONUSERCLICK || l == WM_LBUTTONUP) { if (IsIconic(h)) ShowWindow(h, SW_RESTORE); SetForegroundWindow(h); }
        return 0;
    case WM_APP_TOAST: { Toast* t = (Toast*)l; showToast(*t); delete t; return 0; }
    case WM_APP_MEDIA: { Media* t = (Media*)l; onMedia(*t); delete t; return 0; }
    case WM_APP_STATUS: if (w == 1) note(L"No toast notifications found in Windows Notification Center."); else if (g_drawer) invalidateDrawer(); return 0;
    case WM_DESTROY: toolSound(false, 0); closeList(); removeTray(); audioStop(); mediaStop(); notifyStop(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Start-up trace next to the exe. Deleted once the app has been running for a few seconds, so it only stays behind after a failed start.
static void trace(const char* s) {
    wchar_t p[MAX_PATH + 16];
    GetModuleFileNameW(0, p, MAX_PATH);
    wchar_t* q = wcsrchr(p, L'\\');
    if (!q) return;
    lstrcpyW(q + 1, L"startup.txt");
    if (!s) { DeleteFileW(p); return; }
    HANDLE h = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ, 0, OPEN_ALWAYS, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    char b[160];
    DWORD w, n = wsprintfA(b, "%lu %s\r\n", GetTickCount(), s);
    WriteFile(h, b, n, &w, 0);
    CloseHandle(h);
}

// If the app ever crashes, leave a short technical note next to the exe instead of vanishing silently.
static LONG WINAPI onCrash(EXCEPTION_POINTERS* e) {
    static LONG once;
    if (InterlockedExchange(&once, 1)) return EXCEPTION_EXECUTE_HANDLER;
    static wchar_t path[MAX_PATH + 16], mod[MAX_PATH];
    GetModuleFileNameW(0, path, MAX_PATH);
    wchar_t* s = wcsrchr(path, L'\\');
    if (s) lstrcpyW(s + 1, L"crash.txt");
    static char b[8192];
    int n = 0;
    auto where = [&](void* a) {
        HMODULE h = 0;
        mod[0] = 0;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)a, &h)) GetModuleFileNameW(h, mod, MAX_PATH);
        const wchar_t* f = wcsrchr(mod, L'\\');
        n += wsprintfA(b + n, "%ls + %lX\r\n", f ? f + 1 : L"?", (DWORD)((ULONG_PTR)a - (ULONG_PTR)h));
    };
    n += wsprintfA(b, "Portable Desktop " APP_VERSION " crash, code %08lX, main thread: %ls\r\nat ", e->ExceptionRecord->ExceptionCode, IsWindow(W) && GetWindowThreadProcessId(W, 0) != GetCurrentThreadId() ? L"no" : L"yes");
    where(e->ExceptionRecord->ExceptionAddress);
    CONTEXT c = *e->ContextRecord;
    for (int i = 0; i < 24 && c.Rip; i++) {  // walk the stack
        DWORD64 base = 0, frame = 0;
        void* data = 0;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, 0);
        if (f) RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frame, 0);
        else if (i == 0) { c.Rip = *(DWORD64*)c.Rsp; c.Rsp += 8; }
        else break;
        if (c.Rip) where((void*)c.Rip);
    }
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (h != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(h, b, n, &w, 0); CloseHandle(h); }
    MessageBoxW(0, L"Portable Desktop stopped because of an error.\nDetails were saved to crash.txt in the app folder.", L"Portable Desktop", MB_ICONERROR);
    return EXCEPTION_EXECUTE_HANDLER;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetUnhandledExceptionFilter(onCrash);
    trace(APP_VERSION " start");
    // Opening the app twice brings the first window forward instead of running a second copy.
    CreateMutexW(0, FALSE, L"Local\\PortableDesktop.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND o = FindWindowW(L"PortableDesktopWindow", 0);
        trace(0);
        if (o) { if (IsIconic(o)) ShowWindow(o, SW_RESTORE); SetForegroundWindow(o); }
        return 0;
    }
    if (HWND o = FindWindowW(L"DigitalClockWindow", 0)) PostMessageW(o, WM_CLOSE, 0, 0);  // this app under its old name: take its place
    loadConfig();
    trace("settings loaded");
    if (!drawInit()) { MessageBoxW(0, L"DirectWrite is not available on this PC.", L"Portable Desktop", MB_ICONERROR); return 1; }

    WNDCLASSEXW c = {};
    c.cbSize = sizeof c; c.lpfnWndProc = proc; c.hInstance = inst; c.lpszClassName = L"PortableDesktopWindow";
    c.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    c.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&c);

    POINT pt;
    GetCursorPos(&pt);
    MONITORINFO mi = { sizeof mi };
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    GetMonitorInfoW(mon, &mi);
    // Create on the right monitor first, then size it with that monitor's scale.
    W = CreateWindowExW(0, c.lpszClassName, L"Portable Desktop", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, mi.rcWork.left, mi.rcWork.top, 640, 420, 0, 0, inst, 0);
    if (!W) return 1;
    trace("window created");
    S = GetDpiForWindow(W) / 96.f;
    int aw = mi.rcWork.right - mi.rcWork.left, ah = mi.rcWork.bottom - mi.rcWork.top, ww = min(aw, (int)(1200 * S)), wh = min(ah, (int)(760 * S));
    applyFrame();
    SetWindowPos(W, 0, mi.rcWork.left + (aw - ww) / 2, mi.rcWork.top + (ah - wh) / 2, ww, wh, SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);

    trace("clock drawn");
    // Keep the window invisible until its first frame is painted, so there is no white flash.
    auto dwm = SYS("dwmapi.dll", DwmSetWindowAttribute);
    BOOL cloak = TRUE;
    if (dwm) dwm(W, 13 /*DWMWA_CLOAK*/, &cloak, sizeof cloak);
    if (C.startFs) setFullscreen(true); else ShowWindow(W, SW_SHOW);
    UpdateWindow(W);
    cloak = FALSE;
    if (dwm) dwm(W, 13, &cloak, sizeof cloak);
    SetForegroundWindow(W);
    trace("window shown");
    SetTimer(W, TM_OK, 8000, 0);

    checkTools();
    wake();
    SetTimer(W, TM_NOTIF, 300, 0);  // notifications and media start after the clock is on screen

    MSG m;
    while (GetMessageW(&m, 0, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    SetThreadExecutionState(ES_CONTINUOUS);
    trace(0);
    return 0;
}
