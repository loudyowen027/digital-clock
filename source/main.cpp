// Digital Clock 2 - native Windows version. Window, settings, clock and notification cards.
#include "draw.h"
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
enum { DARK, LIGHT, WALL };
struct Config {
    int theme = DARK; wstr wallpaper; int contain = 0, dim = 35, blur = 0;
    wstr font = L"Segoe UI"; int size = 136; uint32_t color = 0xFFFFFF; int pos = 4;
    int seconds = 0, h24 = 1, date = 1;
    int notif = 1, corner = 3, duration = 8, maxVisible = 3;
    int startFs = 0, autohide = 1, awake = 1;
};
static Config C;
static wstr g_dataDir;

struct IntKey { const char* k; int Config::*v; int lo, hi; };
static const IntKey INTS[] = {
    { "theme", &Config::theme, 0, 2 }, { "contain", &Config::contain, 0, 1 }, { "dim", &Config::dim, 0, 85 }, { "blur", &Config::blur, 0, 24 },
    { "size", &Config::size, 48, 240 }, { "position", &Config::pos, 0, 8 }, { "seconds", &Config::seconds, 0, 1 }, { "24h", &Config::h24, 0, 1 },
    { "date", &Config::date, 0, 1 }, { "notifications", &Config::notif, 0, 1 }, { "corner", &Config::corner, 0, 3 },
    { "duration", &Config::duration, 0, 3600 }, { "max_visible", &Config::maxVisible, 1, 5 }, { "start_fullscreen", &Config::startFs, 0, 1 },
    { "autohide", &Config::autohide, 0, 1 }, { "keep_awake", &Config::awake, 0, 1 },
};
static const char* const POS9[] = { "top-left", "top-center", "top-right", "center-left", "center", "center-right", "bottom-left", "bottom-center", "bottom-right" };
static const char* const POS4[] = { "top-left", "top-right", "bottom-left", "bottom-right" };

static void saveConfig() {
    std::string o;
    for (auto& i : INTS) o += std::string(i.k) + "=" + std::to_string(C.*i.v) + "\r\n";
    char c[16]; snprintf(c, 16, "%06X", (unsigned)C.color);
    o += "color=" + std::string(c) + "\r\nfont=" + utf8(C.font) + "\r\nwallpaper=" + utf8(C.wallpaper) + "\r\n";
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

static void loadConfig() {
    g_dataDir = env(L"APPDATA") + L"\\DigitalClock";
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
    }
    if (C.theme == WALL && !exists(C.wallpaper)) C.theme = DARK;
}

// ================================================================ theme
struct Theme { uint32_t bg, fg; float muted; Col surface, border, hover, card; };
static const Theme THEMES[] = {
    { 0x000000, 0xFFFFFF, .65f, { 0x101013, .98f }, { 0xFFFFFF, .12f }, { 0xFFFFFF, .12f }, { 0x131316, .96f } },
    { 0xF5F5F7, 0x111827, .62f, { 0xFDFDFE, .98f }, { 0x0F172A, .10f }, { 0x0F172A, .08f }, { 0xFFFFFF, .96f } },
    { 0x000000, 0xFFFFFF, .78f, { 0x121216, .95f }, { 0xFFFFFF, .16f }, { 0xFFFFFF, .14f }, { 0x121216, .90f } },
};
static const Theme& T() { return THEMES[C.theme]; }
static Col fg(float a = 1) { return { T().fg, a }; }
static Col muted() { return { T().fg, T().muted }; }
static const Col ACCENT = { 0x38BDF8, 1 }, INK = { 0x0B1120, 1 };

// ================================================================ window state
enum { TM_CLOCK = 1, TM_IDLE, TM_ANIM, TM_EXPIRE, TM_TRAY, TM_NOTIF, TM_NOTE, TM_OK };
static HWND W;
static int cw, ch;  // client size, device pixels
static bool g_fs, g_idle, g_drawer, g_sizing;
static WINDOWPLACEMENT g_wp = { sizeof g_wp };
static float g_bar = 1;       // top bar opacity
static ULONGLONG g_lastTick;
static int g_hoverBtn = -1;
static wstr g_note;           // temporary message in the notification status line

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
    if (C.theme != WALL || cw < 1 || ch < 1 || IsIconic(W)) return;
    if (!loadImage(C.wallpaper, cw, ch, C.contain, g_wall)) return;
    blurColor(g_wall, (int)roundf(C.blur * S * .58f));
}

// ================================================================ clock
static struct { wstr time, date; Surf img; int x = 0, y = 0; } K;

static void clockStrings(wstr& t, wstr& d) {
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

    float pad = max(32.f, min(72.f, vw() * .06f)), avail = max(100.f, vw() - pad * 2) * S, size = (float)C.size;
    BigText m = bigTextSize(t, C.font.c_str(), size);
    if (m.w > avail) { size *= avail / m.w; m = bigTextSize(t, C.font.c_str(), size); }
    TextOpt o;
    o.size = max(13.f, roundf(size * .14f)); o.family = C.font.c_str();
    SIZE ds = {};
    if (!d.empty()) ds = textSize(d, avail / S, o);
    float lineH = size * 1.02f * S;
    int w = max(m.w, (int)ds.cx), h = (int)ceilf(lineH + (d.empty() ? 0 : 12 * S + ds.cy)), P = (int)pad;
    P = (int)(pad * S);
    int col = C.pos % 3, row = C.pos / 3;
    int x = col == 0 ? P : col == 1 ? (cw - w) / 2 : cw - P - w;
    int y = row == 0 ? P : row == 1 ? (ch - h) / 2 : ch - P - h;
    int M = (int)(40 * S) + (int)(size * S * .2f);  // room for the shadow and tall glyphs

    Surf txt;
    txt.alloc(x - M, y - M, w + 2 * M, h + 2 * M);
    if (!txt.p) return;
    float tx = (float)(col == 0 ? x : col == 1 ? x + (w - m.w) / 2 : x + w - m.w);
    bigText(txt, t, C.font.c_str(), size, tx, y + (lineH - m.h) / 2 + m.ascent, { C.color, 1 });
    if (!d.empty()) {
        o.align = col == 0 ? AL_LEFT : col == 1 ? AL_CENTER : AL_RIGHT;
        text(txt, d, x / S, (y + lineH) / S + 12, w / S + 1, { C.color, .72f }, o);
    }
    if (C.theme == WALL) {  // soft shadow keeps the clock readable over a picture
        std::vector<uint8_t> a((size_t)txt.w * txt.h);
        int dy = (int)(4 * S);
        for (int yy = dy; yy < txt.h; yy++) for (int xx = 0; xx < txt.w; xx++) a[(size_t)yy * txt.w + xx] = txt.p[(size_t)(yy - dy) * txt.w + xx] >> 24;
        blurMask(a.data(), txt.w, txt.h, (int)(8 * S));
        for (size_t i = 0; i < a.size(); i++) {
            uint32_t v = txt.p[i], s = (uint32_t)(a[i] * .45f) * (255 - (v >> 24)) / 255;
            txt.p[i] = v + (s << 24);
        }
    }
    K.img.release();
    K.img = txt;
    K.x = txt.x; K.y = txt.y;
    invalidateClock();
}

static void scheduleClock() {
    updateClock(false);
    SYSTEMTIME s;
    GetLocalTime(&s);
    // Wake exactly at the next second, or the next minute when seconds are hidden.
    SetTimer(W, TM_CLOCK, (C.seconds ? 0 : (59 - s.wSecond) * 1000) + 1000 - s.wMilliseconds + 5, 0);
}

// ================================================================ notification cards
struct Card { Surf img; float w, h, y; ULONGLONG born, expire, leaving; bool placed; };
static std::vector<Card*> g_cards;
static const float SH = 26;  // margin around a card for its shadow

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
    if (C.theme != DARK) softShadow(c->img, SH, SH + 5, w, h, 14, SH - 6, C.theme == LIGHT ? .16f : .40f);
    if (C.theme != DARK)  // clear under the card so its colour is not muddied by the shadow
        for (int y = (int)((SH + 1) * S); y < (int)((SH + h - 1) * S); y++)
            for (int x = (int)((SH + 14) * S); x < (int)((SH + w - 14) * S); x++) c->img.p[(size_t)y * c->img.w + x] = 0;
    roundRect(c->img, SH, SH, w, h, 14, T().card, T().border);
    float x = SH, y = SH + 13;

    bool pic = false;
    if (!t.image.empty() && exists(t.image)) {
        Surf im;
        int n = (int)roundf(34 * S);
        if (loadImage(t.image, n, n, false, im)) {  // round the corners by masking
            Surf mk;
            mk.alloc(0, 0, n, n);
            roundRect(mk, 0, 0, n / S, n / S, 10, { 0xFFFFFF, 1 });
            for (int i = 0; i < n * n; i++) {
                uint32_t a = mk.p[i] >> 24, v = im.p[i], o = 0;
                for (int k = 0; k < 32; k += 8) o |= (((v >> k) & 255) * a / 255) << k;
                im.p[i] = o;
            }
            blit(c->img, im, (int)roundf((x + 15) * S), (int)roundf(y * S), 1);
            mk.release();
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
    float want = g_idle && !g_drawer ? 0.f : 1.f;
    if (g_bar != want) {
        float step = dt / 220;
        g_bar = want > g_bar ? min(want, g_bar + step) : max(want, g_bar - step);
        invalidate(0, 0, vw(), 46);
        busy = g_bar != want;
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
enum { B_FULL, B_THEME, B_SET, B_MIN, B_MAX, B_CLOSE, B_COUNT };
static const float CAPW = 94;  // minimize, maximize and close: three 30-wide buttons, 2 apart
static bool btnRect(int b, float& x) {
    float r = vw() - 14;
    if (b >= B_MIN) { if (g_fs) return false; x = r - 30 - (B_CLOSE - b) * 32; return true; }
    if (!g_fs) r -= CAPW + 13 + 4;
    x = r - 30 - (B_SET - b) * 34;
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
    text(s, L"Digital Clock", 14, 14, 200, fg(.88f * g_bar), o);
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
enum Id { I_NONE, I_FONT, I_SIZE, I_COLOR, I_SWATCH, I_POS, I_24H, I_SEC, I_DATE, I_THEME, I_PICK, I_FIT, I_DIM, I_BLUR, I_NOTIF, I_CORNER, I_DUR, I_MAX, I_REAL, I_LAST, I_MOCK, I_FS, I_HIDE, I_AWAKE, I_RESET, I_CLOSE };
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

    head(L"CLOCK");
    add(K_LABEL, x, y, w, 17, 0, 0, L"Font"); y += 23;
    add(K_SELECT, x, y, w, 34, I_FONT, 0, C.font); y += 34 + 12;
    slider(L"Size", I_SIZE, C.size, 48, 240, L"px", x, w); y += 2;
    add(K_LABEL, x, y, w, 17, 0, 0, L"Color"); y += 23;
    add(K_COLOR, x, y, 34, 30, I_COLOR);
    for (int i = 0; i < 6; i++) add(K_SWATCH, x + 44 + i * 29, y + 4, 22, 22, I_SWATCH, i, L"", C.color == SW[i]);
    y += 30 + 12;
    add(K_LABEL, x, y, w, 17, 0, 0, L"Position"); y += 23;
    add(K_SEGBOX, x, y, w, 3 * 24 + 2 * 5 + 14);
    for (int i = 0; i < 9; i++) { float bw = (w - 14 - 10) / 3; add(K_POS, x + 7 + (i % 3) * (bw + 5), y + 7 + (i / 3) * 29, bw, 24, I_POS, i, L"", C.pos == i); }
    y += 96 + 12;
    toggle(L"24-Hour Format", I_24H, C.h24, 8);
    toggle(L"Show Seconds", I_SEC, C.seconds, 8);
    toggle(L"Show Date", I_DATE, C.date, 0);
    y += 20;

    head(L"BACKGROUND");
    seg({ L"Dark", L"Light", L"Wallpaper" }, I_THEME, C.theme, x, y, w, 30); y += 38;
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
    y += 20;

    wstr st;
    bool ok = notifyStatus(st);
    if (!g_note.empty()) st = g_note;
    add(K_HEAD, x, y, w, 15, 0, 0, L"NOTIFICATIONS");
    add(K_PILL, x + w - 78, y - 2, 78, 19, 0, 0, ok ? L"Active" : L"Unavailable", ok); y += 15 + 6;
    TextOpt od;
    od.size = 11; od.maxLines = 3;
    float dh = textSize(st, w, od).cy / S;
    add(K_DETAIL, x, y, w, dh, 0, 0, st); y += dh + 12;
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
            uint32_t c = it.on ? (C.theme == LIGHT ? 0x059669 : 0x34D399) : (C.theme == LIGHT ? 0xB45309 : 0xFBBF24);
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
        if (C.theme == WALL && g_wall.p) {
            if (g_wall.w == cw && g_wall.h == ch) blit(s, g_wall, 0, 0, 1);
            else  // while resizing: quick stretch, sharpened once the size settles
                for (int y = s.cy0; y < s.cy1; y++) for (int x = s.cx0; x < s.cx1; x++)
                    s.p[(size_t)(y - s.y) * s.w + x - s.x] = 0xFF000000 | g_wall.p[(size_t)min(g_wall.h - 1, y * g_wall.h / max(1, ch)) * g_wall.w + min(g_wall.w - 1, x * g_wall.w / max(1, cw))];
            if (C.dim) fillRect(s, s.x / S - 1, s.y / S - 1, s.w / S + 2, s.h / S + 2, { 0, C.dim / 100.f });
        }
        blit(s, K.img, K.x, K.y, 1);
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
static void applyAwake() { SetThreadExecutionState(ES_CONTINUOUS | (C.awake ? ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : 0)); }

static void applyFrame() {
    BOOL dark = C.theme != LIGHT;
    auto set = SYS("dwmapi.dll", DwmSetWindowAttribute);
    if (set) set(W, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
}

static void refresh(bool wall) {  // after any settings change
    if (wall) buildWall();
    updateClock(true);
    scheduleClock();
    invalidateAll();
}

static void wake() {
    if (g_idle) { g_idle = false; startAnim(); SetCursor(LoadCursorW(0, IDC_ARROW)); }
    if (C.autohide && !g_drawer) SetTimer(W, TM_IDLE, 3000, 0); else KillTimer(W, TM_IDLE);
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

static void setTheme(int t) {
    if (t == WALL && !exists(C.wallpaper) && !pickWallpaper()) return;
    if (t == LIGHT && C.color == 0xFFFFFF) C.color = 0x111827;
    else if (t != LIGHT && C.color == 0x111827) C.color = 0xFFFFFF;
    C.theme = t;
    clearCards();
    applyFrame();
    saveConfig();
    refresh(true);
}

static void applyNotif() {
    if (C.notif) notifyStart(W); else { notifyStop(); clearCards(); }
    invalidateAll();
}

static void note(const wchar_t* s) { g_note = s; SetTimer(W, TM_NOTE, 5000, 0); if (g_drawer) invalidateDrawer(); }

// Sends a genuine Windows notification from this app, to prove the whole path works.
static void realTest() {
    auto notify = SYS("shell32.dll", Shell_NotifyIconW);
    if (!notify || g_busyTest) return;
    if (!C.notif) { note(L"Turn on \"Show Windows Notifications\" first."); return; }
    NOTIFYICONDATAW n = {};
    n.cbSize = sizeof n; n.hWnd = W; n.uID = 1; n.uFlags = NIF_ICON | NIF_TIP;
    n.hIcon = LoadIconW(GetModuleHandleW(0), MAKEINTRESOURCEW(1));
    lstrcpyW(n.szTip, L"Digital Clock");
    notify(NIM_ADD, &n);
    n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_INFO;
    lstrcpyW(n.szInfoTitle, L"Digital Clock Test");
    lstrcpyW(n.szInfo, L"Real Windows notification test");
    notify(NIM_MODIFY, &n);
    g_busyTest = true;
    SetTimer(W, TM_TRAY, 6000, 0);
}

static void removeTray() {
    KillTimer(W, TM_TRAY);
    if (!g_busyTest) return;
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
    if (C.theme != LIGHT) { auto th = (HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR))sysProc(L"uxtheme.dll", "SetWindowTheme"); if (th) th(g_list, L"DarkMode_Explorer", 0); }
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
    HBRUSH b = CreateSolidBrush(rgb(sel ? 0x38BDF8 : C.theme == LIGHT ? 0xFFFFFF : 0x18181B));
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
    int* t = it.id == I_SIZE ? &C.size : it.id == I_DIM ? &C.dim : it.id == I_BLUR ? &C.blur : &C.maxVisible;
    bool ch_ = *t != v;
    *t = v;
    if (ch_ && it.id == I_SIZE) updateClock(true);
    if (ch_ && it.id == I_DIM) invalidateAll();
    if (done) { saveConfig(); if (it.id == I_BLUR) { buildWall(); invalidateAll(); } }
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
    case I_FS: C.startFs ^= 1; break;
    case I_HIDE: C.autohide ^= 1; break;
    case I_AWAKE: C.awake ^= 1; applyAwake(); break;
    case I_RESET: C = Config(); clearCards(); applyFrame(); applyAwake(); applyNotif(); saveConfig(); refresh(true); return;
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
    if (g_drawer) {
        int h = hitItem(x, y);
        if (h != g_hover) { g_hover = h; invalidateDrawer(); }
        return;
    }
    int b = hitBtn(x, y);
    if (b != g_hoverBtn) { g_hoverBtn = b; invalidate(0, 0, vw(), 46); }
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
    switch (hitBtn(x, y)) {
    case B_FULL: setFullscreen(!g_fs); return;
    case B_THEME: setTheme(C.theme == LIGHT ? DARK : LIGHT); return;
    case B_SET: setDrawer(true); return;
    case B_MIN: ShowWindow(W, SW_MINIMIZE); return;
    case B_MAX: g_hoverBtn = -1; ShowWindow(W, IsZoomed(W) ? SW_RESTORE : SW_MAXIMIZE); return;
    case B_CLOSE: DestroyWindow(W); return;
    }
    if (Card* c = hitCard(x, y)) { dismiss(c); return; }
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
    invalidateAll();
}

static void trace(const char* s);
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCCREATE: W = h; break;  // messages can arrive before CreateWindowEx returns
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_SIZE:
        if (w == SIZE_MINIMIZED) { KillTimer(h, TM_CLOCK); clearCards(); closeList(); g_wall.release(); return 0; }
        onResize();
        scheduleClock();
        return 0;
    case WM_ENTERSIZEMOVE: g_sizing = true; closeList(); return 0;
    case WM_EXITSIZEMOVE: g_sizing = false; if (C.theme == WALL && (g_wall.w != cw || g_wall.h != ch)) { buildWall(); invalidateAll(); } return 0;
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
        if (g_drawer && g_hover != -1 && !g_dragId) { g_hover = -1; invalidateDrawer(); }
        return 0;
    case WM_LBUTTONDOWN: onDown(GET_X_LPARAM(l) / S, GET_Y_LPARAM(l) / S); return 0;
    case WM_LBUTTONUP:
        if (g_dragId) { for (auto& it : g_items) if (it.kind == K_SLIDER && it.id == g_dragId) { slideTo(Item(it), GET_X_LPARAM(l) / S, true); break; } }
        if (g_dragId || g_dragBar >= 0) { g_dragId = 0; g_dragBar = -1; ReleaseCapture(); invalidateDrawer(); }
        return 0;
    case WM_CAPTURECHANGED: if (g_dragId || g_dragBar >= 0) { g_dragId = 0; g_dragBar = -1; saveConfig(); } return 0;
    case WM_MOUSEWHEEL:
        wake();
        if (g_drawer) { closeList(); g_scroll = max(0.f, min(maxScroll(), g_scroll - GET_WHEEL_DELTA_WPARAM(w) * .6f)); invalidateDrawer(); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT || LOWORD(l) == HTCAPTION) {
            if (g_idle) { SetCursor(0); return TRUE; }
            POINT p;
            GetCursorPos(&p); ScreenToClient(h, &p);
            float x = p.x / S, y = p.y / S;
            bool hand = g_drawer ? hitItem(x, y) != -1 : hitBtn(x, y) >= 0 || hitCard(x, y);
            SetCursor(LoadCursorW(0, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_KEYDOWN:
        wake();
        if (w == VK_F11) setFullscreen(!g_fs);
        else if (w == VK_ESCAPE) { if (g_drawer) setDrawer(false); else if (g_fs) setFullscreen(false); }
        return 0;
    case WM_TIMER:
        switch (w) {
        case TM_CLOCK: scheduleClock(); break;
        case TM_ANIM: animTick(); break;
        case TM_IDLE:
            KillTimer(h, TM_IDLE);
            if (C.autohide && !g_drawer && !g_idle) {
                g_idle = true; g_hoverBtn = -1; startAnim();
                POINT p; GetCursorPos(&p);
                if (WindowFromPoint(p) == h) SetCursor(0);
            }
            break;
        case TM_EXPIRE: {
            ULONGLONG now = GetTickCount64();
            for (auto c : g_cards) if (c->expire && now >= c->expire) dismiss(c);
            armExpiry();
            break;
        }
        case TM_TRAY: removeTray(); break;
        case TM_OK: KillTimer(h, TM_OK); trace(0); break;
        case TM_NOTIF: KillTimer(h, TM_NOTIF); if (C.notif) notifyStart(h); break;
        case TM_NOTE: KillTimer(h, TM_NOTE); g_note.clear(); if (g_drawer) invalidateDrawer(); break;
        }
        return 0;
    case WM_TIMECHANGE: case WM_POWERBROADCAST: if (!IsIconic(h)) scheduleClock(); break;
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
        return (LRESULT)(C.theme == LIGHT ? (HBRUSH)GetStockObject(WHITE_BRUSH) : d);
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
    case WM_APP_TOAST: { Toast* t = (Toast*)l; showToast(*t); delete t; return 0; }
    case WM_APP_STATUS: if (w == 1) note(L"No toast notifications found in Windows Notification Center."); else if (g_drawer) invalidateDrawer(); return 0;
    case WM_DESTROY: closeList(); removeTray(); notifyStop(); PostQuitMessage(0); return 0;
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
    n += wsprintfA(b, "Digital Clock 2.1.0 crash, code %08lX, main thread: %ls\r\nat ", e->ExceptionRecord->ExceptionCode, IsWindow(W) && GetWindowThreadProcessId(W, 0) != GetCurrentThreadId() ? L"no" : L"yes");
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
    MessageBoxW(0, L"Digital Clock stopped because of an error.\nDetails were saved to crash.txt in the app folder.", L"Digital Clock", MB_ICONERROR);
    return EXCEPTION_EXECUTE_HANDLER;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetUnhandledExceptionFilter(onCrash);
    trace("2.1.0 start");
    // Opening the app twice brings the first window forward instead of running a second copy.
    CreateMutexW(0, FALSE, L"Local\\DigitalClock.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND o = FindWindowW(L"DigitalClockWindow", 0);
        trace(0);
        if (o) { if (IsIconic(o)) ShowWindow(o, SW_RESTORE); SetForegroundWindow(o); }
        return 0;
    }
    loadConfig();
    trace("settings loaded");
    if (!drawInit()) { MessageBoxW(0, L"DirectWrite is not available on this PC.", L"Digital Clock", MB_ICONERROR); return 1; }

    WNDCLASSEXW c = {};
    c.cbSize = sizeof c; c.lpfnWndProc = proc; c.hInstance = inst; c.lpszClassName = L"DigitalClockWindow";
    c.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    c.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&c);

    POINT pt;
    GetCursorPos(&pt);
    MONITORINFO mi = { sizeof mi };
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    GetMonitorInfoW(mon, &mi);
    // Create on the right monitor first, then size it with that monitor's scale.
    W = CreateWindowExW(0, c.lpszClassName, L"Digital Clock", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, mi.rcWork.left, mi.rcWork.top, 640, 420, 0, 0, inst, 0);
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

    applyAwake();
    scheduleClock();
    wake();
    SetTimer(W, TM_NOTIF, 300, 0);  // notifications start after the clock is on screen

    MSG m;
    while (GetMessageW(&m, 0, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    SetThreadExecutionState(ES_CONTINUOUS);
    trace(0);
    return 0;
}
