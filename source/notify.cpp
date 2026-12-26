// Reads Windows notifications on one low-priority background thread.
//   1. The Windows notification database (read directly, only when its files change).
//   2. A hook on the toast popup window, limited to the Windows shell process, for toasts that never reach the database.
#include "app.h"
#include <objbase.h>
#include <oleauto.h>
#include <uiautomationclient.h>
#include <tlhelp32.h>
#include <shobjidl.h>
#include <wctype.h>
#include <algorithm>

// ---------------------------------------------------------------- state
static HWND g_target;
static HANDLE g_thread, g_wake;
static volatile LONG g_stop, g_latest;
static CRITICAL_SECTION g_cs;
static bool g_csInit;
static wstr g_dbText = L"Starting...", g_hookText = L"Starting...";
static bool g_dbOk, g_hookOk;

static void setStatus(bool db, bool ok, const wstr& t) {
    EnterCriticalSection(&g_cs);
    wstr& cur = db ? g_dbText : g_hookText;
    bool changed = cur != t;
    cur = t;
    (db ? g_dbOk : g_hookOk) = ok;
    LeaveCriticalSection(&g_cs);
    if (changed) PostMessageW(g_target, WM_APP_STATUS, 0, 0);
}

bool notifyStatus(wstr& text) {
    if (!g_thread) { text = L"Disabled in settings"; return false; }
    EnterCriticalSection(&g_cs);
    text = L"Live Hook: " + g_hookText + L" \x2022 Windows DB: " + g_dbText;
    bool ok = g_dbOk || g_hookOk;
    LeaveCriticalSection(&g_cs);
    return ok;
}

// ---------------------------------------------------------------- small string helpers
static wstr lower(wstr s) { for (auto& c : s) c = towlower(c); return s; }
static wstr trim(const wstr& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) a++;
    while (b > a && iswspace(s[b - 1])) b--;
    return s.substr(a, b - a);
}
static bool has(const wstr& s, const wchar_t* sub) { return s.find(sub) != wstr::npos; }

static void appendCodepoint(wstr& o, unsigned long cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000)) return;
    if (cp >= 0x10000) { cp -= 0x10000; o += (wchar_t)(0xD800 + (cp >> 10)); o += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
    else o += (wchar_t)cp;
}

// Strips tags, decodes entities and CDATA in one pass.
static wstr xmlText(const wstr& s) {
    wstr o;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '<') {
            if (s.compare(i, 9, L"<![CDATA[") == 0) {
                size_t e = s.find(L"]]>", i);
                if (e == wstr::npos) e = s.size();
                o.append(s, i + 9, e - i - 9);
                i = e + 3;
            } else {
                size_t e = s.find(L'>', i);
                if (e == wstr::npos) break;
                i = e + 1;
            }
        } else if (s[i] == '&') {
            size_t e = s.find(L';', i);
            if (e == wstr::npos || e - i > 12) { o += s[i++]; continue; }
            wstr n = s.substr(i + 1, e - i - 1);
            if (n == L"lt") o += L'<';
            else if (n == L"gt") o += L'>';
            else if (n == L"quot") o += L'"';
            else if (n == L"apos") o += L'\'';
            else if (n == L"amp") o += L'&';
            else if (n.size() > 1 && n[0] == '#')
                appendCodepoint(o, (n[1] == 'x' || n[1] == 'X') ? wcstoul(n.c_str() + 2, 0, 16) : wcstoul(n.c_str() + 1, 0, 10));
            else { o += s[i++]; continue; }
            i = e + 1;
        } else o += s[i++];
    }
    return trim(o);
}

static wstr attr(const wstr& tag, const wchar_t* name) {
    wstr l = lower(tag);
    size_t n = wcslen(name);
    for (size_t p = l.find(name); p != wstr::npos; p = l.find(name, p + 1)) {
        if (p == 0 || !iswspace(l[p - 1])) continue;
        size_t q = p + n;
        while (q < l.size() && iswspace(l[q])) q++;
        if (q >= l.size() || l[q] != '=') continue;
        q++;
        while (q < l.size() && iswspace(l[q])) q++;
        if (q >= l.size() || (l[q] != '"' && l[q] != '\'')) continue;
        size_t e = tag.find(tag[q], q + 1);
        if (e == wstr::npos) return L"";
        return xmlText(tag.substr(q + 1, e - q - 1));
    }
    return L"";
}

// Only plain local drive paths are accepted, never network paths.
static wstr localPath(wstr s) {
    bool url = lower(s.substr(0, 8)) == L"file:///";
    if (url) {
        std::string u = utf8(s.substr(8)), d;
        for (size_t i = 0; i < u.size(); i++) {
            if (u[i] == '%' && i + 2 < u.size() && isxdigit((unsigned char)u[i + 1]) && isxdigit((unsigned char)u[i + 2])) {
                char h[3] = { u[i + 1], u[i + 2], 0 };
                d += (char)strtol(h, 0, 16);
                i += 2;
            } else d += u[i];
        }
        s = utf16(d.c_str(), (int)d.size());
    }
    for (auto& c : s) if (c == '/') c = '\\';
    if (s.size() > 3 && iswalpha(s[0]) && s[1] == ':' && s[2] == '\\') return s;
    return L"";
}

static void parseToast(const wstr& xml, Toast& t) {
    wstr l = lower(xml);
    int n = 0;
    for (size_t p = l.find(L"<text"); p != wstr::npos; p = l.find(L"<text", p + 5)) {
        if (p + 5 < l.size() && (iswalnum(l[p + 5]))) continue;
        size_t e = l.find(L'>', p);
        if (e == wstr::npos) break;
        if (l[e - 1] == '/') continue;
        size_t c = l.find(L"</text>", e);
        if (c == wstr::npos) break;
        wstr v = xmlText(xml.substr(e + 1, c - e - 1));
        if (v.empty() || lower(attr(xml.substr(p, e - p), L"placement")) == L"attribution") continue;
        if (n++ == 0) t.title = v;
        else { if (!t.body.empty()) t.body += L" \x2014 "; t.body += v; }
    }
    for (size_t p = l.find(L"<image"); p != wstr::npos; p = l.find(L"<image", p + 6)) {
        size_t e = l.find(L'>', p);
        if (e == wstr::npos) break;
        wstr tag = xml.substr(p, e - p), src = localPath(attr(tag, L"src"));
        if (src.empty()) continue;
        t.image = src;
        if (lower(attr(tag, L"placement")) == L"applogooverride") break;
    }
}

// ---------------------------------------------------------------- app names
struct Hint { const wchar_t* match; const wchar_t* name; uint32_t accent; };
static const Hint HINTS[] = {
    { L"whatsapp", L"WhatsApp", 0x25D366 }, { L"telegram", L"Telegram", 0x2AABEE }, { L"discord", L"Discord", 0x5865F2 },
    { L"slack", L"Slack", 0xE01E5A }, { L"teams", L"Microsoft Teams", 0x6264A7 }, { L"outlook", L"Outlook", 0x0078D4 },
    { L"chrome", L"Google Chrome", 0x4285F4 }, { L"msedge", L"Microsoft Edge", 0x0078D7 }, { L"microsoftedge", L"Microsoft Edge", 0x0078D7 },
    { L"microsoft edge", L"Microsoft Edge", 0x0078D7 }, { L"firefox", L"Firefox", 0xFF7139 }, { L"spotify", L"Spotify", 0x1DB954 },
    { L"signal", L"Signal", 0x3A76F0 }, { L"instagram", L"Instagram", 0xE4405F }, { L"messenger", L"Messenger", 0x0084FF },
    { L"windowscommunicationsapps", L"Mail", 0x0078D4 }, { L"screensketch", L"Snipping Tool", 0x60CDFF }, { L"snipping", L"Snipping Tool", 0x60CDFF },
    { L"windows.defender", L"Windows Security", 0x0078D4 }, { L"securityhealth", L"Windows Security", 0x0078D4 },
    { L"naver.line", L"LINE", 0x06C755 }, { L"notify icon generated aumid", L"Windows", 0x64748B }, { L"notifyicongeneratedaumid", L"Windows", 0x64748B },
};

// Whole-word match, so "LINE" does not swallow names such as "Online" or "Pipeline".
static bool word(const wstr& s, const wchar_t* w) {
    size_t n = wcslen(w);
    for (size_t p = s.find(w); p != wstr::npos; p = s.find(w, p + 1))
        if ((p == 0 || !iswalpha(s[p - 1])) && (p + n >= s.size() || !iswalpha(s[p + n]))) return true;
    return false;
}

static wstr shellName(const wstr& aumid) {
    wstr out;
    auto parse = SYS("shell32.dll", SHCreateItemFromParsingName);
    IShellItem* it = 0;
    if (parse && SUCCEEDED(parse((L"shell:AppsFolder\\" + aumid).c_str(), 0, IID_IShellItem, (void**)&it)) && it) {
        PWSTR s = 0;
        if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &s)) && s) { out = s; SYS("ole32.dll", CoTaskMemFree)(s); }
        it->Release();
    }
    return out;
}

static void appInfo(const wstr& idRaw, bool isAumid, Toast& t) {
    wstr id = trim(idRaw), l = lower(id);
    t.accent = 0x3B82F6;
    if (id.empty()) { t.app = L"Windows"; t.accent = 0x64748B; return; }
    for (auto& h : HINTS) if (has(l, h.match)) { t.app = h.name; t.accent = h.accent; return; }
    if (word(l, L"line")) { t.app = L"LINE"; t.accent = 0x06C755; return; }
    if (word(l, L"mail")) { t.app = L"Mail"; t.accent = 0x0078D4; return; }
    if (!isAumid) { t.app = id; if (l == L"windows") t.accent = 0x64748B; return; }

    static std::vector<std::pair<wstr, wstr>> cache;
    for (auto& c : cache) if (c.first == l) { t.app = c.second; return; }
    wstr name = shellName(id);
    if (name.empty()) {
        name = id;
        size_t p = name.rfind(L'\\');
        if (p != wstr::npos) { name = name.substr(p + 1); if ((p = name.rfind(L'.')) != wstr::npos) name.resize(p); }
        else {
            if ((p = name.find(L'!')) != wstr::npos) name.resize(p);
            if (name.size() > 14 && name[name.size() - 14] == '_') name.resize(name.size() - 14);
            while (!name.empty() && name.back() == '.') name.pop_back();
            if ((p = name.rfind(L'.')) != wstr::npos) name = name.substr(p + 1);
        }
        wstr spaced;
        for (size_t i = 0; i < name.size(); i++) {
            if (i && iswupper(name[i]) && iswlower(name[i - 1])) spaced += L' ';
            spaced += name[i];
        }
        name = spaced.empty() ? L"Notification" : spaced;
    }
    if (cache.size() > 100) cache.clear();
    cache.push_back({ l, name });
    t.app = name;
}

// ---------------------------------------------------------------- delivery with de-duplication
static void deliver(Toast* t) {
    static std::vector<std::pair<wstr, ULONGLONG>> recent;
    ULONGLONG now = GetTickCount64();
    for (size_t i = 0; i < recent.size();)
        if (now - recent[i].second > 8000) recent.erase(recent.begin() + i); else i++;
    wstr key = lower(trim(t->title)) + L"\x1f" + lower(trim(t->body));
    for (auto& r : recent) if (r.first == key) { delete t; return; }
    recent.push_back({ key, now });
    if (!PostMessageW(g_target, WM_APP_TOAST, 0, (LPARAM)t)) delete t;
}

// ---------------------------------------------------------------- notification database (winsqlite3.dll ships with Windows)
struct sqlite3; struct sqlite3_stmt;
static struct {
    int (*open)(const char*, sqlite3**, int, const char*);
    int (*close)(sqlite3*);
    int (*busy)(sqlite3*, int);
    int (*prepare)(sqlite3*, const char*, int, sqlite3_stmt**, const char**);
    int (*step)(sqlite3_stmt*);
    int (*finalize)(sqlite3_stmt*);
    long long (*i64)(sqlite3_stmt*, int);
    const void* (*blob)(sqlite3_stmt*, int);
    int (*bytes)(sqlite3_stmt*, int);
    const unsigned char* (*text)(sqlite3_stmt*, int);
} sq;

static bool loadSqlite() {
    if (sq.open) return true;
#define L(field, name) *(FARPROC*)&sq.field = sysProc(L"winsqlite3.dll", name)
    L(close, "sqlite3_close"); L(busy, "sqlite3_busy_timeout"); L(prepare, "sqlite3_prepare_v2"); L(step, "sqlite3_step");
    L(finalize, "sqlite3_finalize"); L(i64, "sqlite3_column_int64"); L(blob, "sqlite3_column_blob");
    L(bytes, "sqlite3_column_bytes"); L(text, "sqlite3_column_text"); L(open, "sqlite3_open_v2");
#undef L
    return sq.open && sq.close && sq.prepare && sq.step && sq.finalize && sq.i64 && sq.blob && sq.bytes && sq.text && sq.busy;
}

static wstr g_dir, g_db, g_snap;
static bool g_useSnapshot;

static bool copyShared(const wstr& from, const wstr& to) {
    HANDLE a = CreateFileW(from.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, 0);
    if (a == INVALID_HANDLE_VALUE) return false;
    HANDLE b = CreateFileW(to.c_str(), GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, 0);
    bool ok = b != INVALID_HANDLE_VALUE;
    if (ok) {
        std::vector<char> buf(256 * 1024);
        DWORD n, w;
        while ((ok = ReadFile(a, buf.data(), (DWORD)buf.size(), &n, 0)) && n)
            if (!WriteFile(b, buf.data(), n, &w, 0) || w != n) { ok = false; break; }
        CloseHandle(b);
    }
    CloseHandle(a);
    return ok;
}

static void dropSnapshot() {
    if (g_snap.empty()) return;
    const wchar_t* ext[] = { L"", L"-wal", L"-shm" };
    for (auto e : ext) DeleteFileW((g_snap + e).c_str());
}

struct Row { long long id, arrival; int len; wstr handler; wstr xml; };

static wstr decodePayload(const void* p, int n) {
    const unsigned char* b = (const unsigned char*)p;
    if (!b || n <= 0) return L"";
    wstr s;
    if (n >= 2 && b[0] == 0xFF && b[1] == 0xFE) s.assign((const wchar_t*)(b + 2), (n - 2) / 2);
    else if (n >= 4 && b[1] == 0 && b[3] == 0) s.assign((const wchar_t*)b, n / 2);
    else s = utf16((const char*)b, n);
    size_t z;
    while ((z = s.find(L'\0')) != wstr::npos) s.erase(z, 1);
    return s;
}

struct Key { long long id, arrival; int len; bool operator==(const Key& o) const { return id == o.id && arrival == o.arrival && len == o.len; } };
static std::vector<Key> g_seen;
static bool g_primed;
static long long g_newest;  // newest arrival handled so far

// Rows are "new" only when they also arrived recently: clearing a notification pulls an old one into the top 40.
static bool isNew(const Row& r) {
    for (auto& k : g_seen) if (k == Key{ r.id, r.arrival, r.len }) return false;
    return r.arrival ? r.arrival > g_newest - 100000000LL : r.id > g_newest;
}

// Reads the newest rows. Payloads are only fetched for rows that have not been seen yet.
static bool readRows(const wstr& path, bool snapshot, bool all, std::vector<Row>& rows, int& total) {
    sqlite3* db = 0;
    bool ok = false;
    // Snapshot: read-write on our own temp copy so SQLite can replay the WAL. Live file: strictly read-only.
    if (sq.open(utf8(path).c_str(), &db, snapshot ? 2 : 1, 0) == 0) {
        sq.busy(db, 200);
        const char* sql[] = {
            "SELECT n.Id,n.ArrivalTime,length(n.Payload),h.PrimaryId,n.Payload,"
            "(SELECT COUNT(*) FROM Notification WHERE LOWER(COALESCE(Type,'toast')) NOT IN ('tile','badge','raw')) "
            "FROM Notification n LEFT JOIN NotificationHandler h ON n.HandlerId=h.RecordId "
            "WHERE LOWER(COALESCE(n.Type,'toast')) NOT IN ('tile','badge','raw') ORDER BY n.ArrivalTime DESC,n.Id DESC LIMIT 40",
            "SELECT n.Id,0,length(n.Payload),'',n.Payload,0 FROM Notification n ORDER BY n.Id DESC LIMIT 40"
        };
        for (int q = 0; q < 2 && !ok; q++) {
            sqlite3_stmt* st = 0;
            if (sq.prepare(db, sql[q], -1, &st, 0) != 0) continue;
            int rc;
            rows.clear(); total = 0;
            while ((rc = sq.step(st)) == 100) {
                Row r;
                r.id = sq.i64(st, 0); r.arrival = sq.i64(st, 1); r.len = (int)sq.i64(st, 2);
                total = (int)sq.i64(st, 5);
                if (all || (g_primed && isNew(r))) {
                    const char* h = (const char*)sq.text(st, 3);
                    r.handler = h ? utf16(h) : L"";
                    const void* b = sq.blob(st, 4);
                    r.xml = decodePayload(b, sq.bytes(st, 4));
                }
                rows.push_back(r);
            }
            sq.finalize(st);
            ok = rc == 101;
            if (rc == 5 || rc == 6) break;  // busy/locked: no point trying the simpler query
        }
    }
    if (db) sq.close(db);
    return ok;
}

static bool fetchRows(bool all, std::vector<Row>& rows) {
    if (!loadSqlite()) { setStatus(true, false, L"SQLite unavailable"); return false; }
    if (GetFileAttributesW(g_db.c_str()) == INVALID_FILE_ATTRIBUTES) { setStatus(true, false, L"WPN DB not found"); return false; }
    int total = 0;
    bool ok = false;
    if (!g_useSnapshot) {
        for (int i = 0; i < 2 && !ok; i++) { if (i) Sleep(60); ok = readRows(g_db, false, all, rows, total); }
        if (!ok) g_useSnapshot = true;  // Windows keeps the file locked on this PC: fall back to a temp copy
    }
    if (!ok) {
        dropSnapshot();
        if (copyShared(g_db, g_snap)) {
            copyShared(g_db + L"-wal", g_snap + L"-wal");
            ok = readRows(g_snap, true, all, rows, total);
        }
        dropSnapshot();
    }
    if (ok) setStatus(true, true, std::to_wstring(total) + L" stored");
    else setStatus(true, false, L"Unable to read Windows DB");
    return ok;
}

static Toast* rowToast(const Row& r) {
    Toast* t = new Toast();
    parseToast(r.xml, *t);
    if (t->title.empty() && t->body.empty()) { delete t; return 0; }
    appInfo(r.handler, true, *t);
    if (t->title.empty()) t->title = t->app;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    long long n = ((long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
    long long a = r.arrival > 0 && r.arrival <= n + 864000000000LL ? r.arrival : n;
    t->time.dwLowDateTime = (DWORD)a; t->time.dwHighDateTime = (DWORD)(a >> 32);
    return t;
}

static bool checkDb() {
    std::vector<Row> rows;
    if (!fetchRows(false, rows)) return false;
    if (g_primed)
        for (size_t i = rows.size(); i-- > 0;) {  // oldest first
            if (rows[i].xml.empty()) continue;
            if (Toast* t = rowToast(rows[i])) deliver(t);
        }
    g_seen.clear();
    for (auto& r : rows) {
        g_seen.push_back({ r.id, r.arrival, r.len });
        g_newest = std::max(g_newest, r.arrival ? r.arrival : r.id);
    }
    g_primed = true;
    return true;
}

static void sendLatest() {
    std::vector<Row> rows;
    if (fetchRows(true, rows))
        for (auto& r : rows)
            if (Toast* t = rowToast(r)) { if (!PostMessageW(g_target, WM_APP_TOAST, 0, (LPARAM)t)) delete t; return; }
    PostMessageW(g_target, WM_APP_STATUS, 1, 0);
}

static ULONGLONG fileStamp(const wstr& p) {
    // Opening the file returns its true write time; the directory listing can lag behind.
    HANDLE h = CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION i;
    ULONGLONG v = 0;
    if (GetFileInformationByHandle(h, &i))
        v = ((((ULONGLONG)i.ftLastWriteTime.dwHighDateTime << 32) | i.ftLastWriteTime.dwLowDateTime) * 31) ^ i.nFileSizeLow;
    CloseHandle(h);
    return v;
}

// ---------------------------------------------------------------- toast popup hook
static HWINEVENTHOOK g_hooks[4];
static HANDLE g_shell[2];
static std::vector<std::pair<HWND, ULONGLONG>> g_pending;
static IUIAutomation* g_uia;

static void CALLBACK onWinEvent(HWINEVENTHOOK, DWORD, HWND hwnd, LONG obj, LONG child, DWORD, DWORD) {
    if (!hwnd || obj != OBJID_WINDOW || child != 0) return;
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (!root) root = hwnd;
    for (auto& p : g_pending) if (p.first == root) return;
    g_pending.push_back({ root, GetTickCount64() + 80 });  // give the popup a moment to fill in its text
}

static void unhook() {
    for (auto& h : g_hooks) if (h) { UnhookWinEvent(h); h = 0; }
    for (auto& h : g_shell) if (h) { CloseHandle(h); h = 0; }
}

static void hookShell() {
    for (auto h : g_shell) if (h && WaitForSingleObject(h, 0) == WAIT_TIMEOUT) return;  // still attached
    unhook();
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    int n = 0;
    if (s != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W e = { sizeof e };
        DWORD mySession = 0, session;
        ProcessIdToSessionId(GetCurrentProcessId(), &mySession);
        for (BOOL ok = Process32FirstW(s, &e); ok && n < 2; ok = Process32NextW(s, &e)) {
            if (_wcsicmp(e.szExeFile, L"ShellExperienceHost.exe") && _wcsicmp(e.szExeFile, L"ShellHost.exe")) continue;
            if (!ProcessIdToSessionId(e.th32ProcessID, &session) || session != mySession) continue;
            HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, e.th32ProcessID);
            if (!p) continue;
            g_shell[n] = p;
            g_hooks[n * 2] = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, 0, onWinEvent, e.th32ProcessID, 0, WINEVENT_OUTOFCONTEXT);
            g_hooks[n * 2 + 1] = SetWinEventHook(0x8018 /*UNCLOAKED*/, 0x8018, 0, onWinEvent, e.th32ProcessID, 0, WINEVENT_OUTOFCONTEXT);
            n++;
        }
        CloseHandle(s);
    }
    setStatus(false, n > 0, n > 0 ? L"Active" : L"Waiting for Windows shell");
}

static wstr elName(IUIAutomationElement* e) {
    BSTR b = 0;
    wstr s;
    if (e && SUCCEEDED(e->get_CurrentName(&b)) && b) { s = trim(b); SYS("oleaut32.dll", SysFreeString)(b); }
    return s;
}

static IUIAutomationElement* findId(IUIAutomationElement* root, const wchar_t* id) {
    VARIANT v;
    v.vt = VT_BSTR;
    v.bstrVal = SYS("oleaut32.dll", SysAllocString)(id);
    IUIAutomationCondition* c = 0;
    IUIAutomationElement* r = 0;
    if (SUCCEEDED(g_uia->CreatePropertyCondition(UIA_AutomationIdPropertyId, v, &c)) && c) {
        root->FindFirst(TreeScope_Descendants, c, &r);
        c->Release();
    }
    SYS("oleaut32.dll", SysFreeString)(v.bstrVal);
    return r;
}

static wstr textById(IUIAutomationElement* root, const wchar_t* id) {
    IUIAutomationElement* e = findId(root, id);
    wstr s = elName(e);
    if (e) e->Release();
    return s;
}

static void readPopup(HWND hwnd) {
    if (!IsWindow(hwnd)) return;
    if (!g_uia) {
        SYS("ole32.dll", CoCreateInstance)(CLSID_CUIAutomation, 0, CLSCTX_INPROC_SERVER, IID_IUIAutomation, (void**)&g_uia);
        if (!g_uia) { setStatus(false, false, L"UI Automation unavailable"); return; }
    }
    IUIAutomationElement *win = 0, *view = 0;
    if (FAILED(g_uia->ElementFromHandle(hwnd, &win)) || !win) return;
    const wchar_t* ids[] = { L"NormalToastView", L"ToastContentHost", L"TitleText" };
    for (auto id : ids) if ((view = findId(win, id))) break;
    if (view) {
        wstr app = textById(win, L"SenderName");
        if (app.empty()) app = textById(win, L"AppNameText");
        wstr title = textById(win, L"TitleText"), body = textById(win, L"MessageText");
        if (title.empty() && body.empty()) {
            VARIANT v;
            v.vt = VT_I4; v.lVal = UIA_TextControlTypeId;
            IUIAutomationCondition* c = 0;
            IUIAutomationElementArray* a = 0;
            std::vector<wstr> lines;
            if (SUCCEEDED(g_uia->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &c)) && c) {
                if (SUCCEEDED(view->FindAll(TreeScope_Descendants, c, &a)) && a) {
                    int n = 0;
                    a->get_Length(&n);
                    for (int i = 0; i < n && i < 20; i++) {
                        IUIAutomationElement* e = 0;
                        if (FAILED(a->GetElement(i, &e)) || !e) continue;
                        wstr s = elName(e);
                        e->Release();
                        bool dup = s.empty();
                        for (auto& l : lines) if (l == s) dup = true;
                        if (!dup) lines.push_back(s);
                    }
                    a->Release();
                }
                c->Release();
            }
            size_t i = 0;
            if (lines.size() >= 3) { if (app.empty()) app = lines[0]; i = 1; }
            if (i < lines.size()) title = lines[i++];
            for (; i < lines.size(); i++) { if (!body.empty()) body += L" \x2014 "; body += lines[i]; }
        }
        if (!title.empty() || !body.empty()) {
            Toast* t = new Toast();
            appInfo(app, false, *t);
            t->title = title.empty() ? t->app : title;
            t->body = body;
            GetSystemTimeAsFileTime(&t->time);
            deliver(t);
        }
        view->Release();
    }
    win->Release();
}

// ---------------------------------------------------------------- worker
static DWORD WINAPI worker(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    SYS("ole32.dll", CoInitializeEx)(0, COINIT_MULTITHREADED);
    wchar_t buf[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    g_dir = wstr(buf) + L"\\Microsoft\\Windows\\Notifications";
    g_db = g_dir + L"\\wpndatabase.db";
    GetTempPathW(MAX_PATH, buf);
    g_snap = wstr(buf) + L"PortableDesktop-wpn.db";
    g_primed = false; g_newest = 0; g_useSnapshot = false; g_seen.clear();

    ULONGLONG lastStamp = 0, lastHookCheck = GetTickCount64(), retryAt = 0;
    hookShell();
    HANDLE dir = FindFirstChangeNotificationW(g_dir.c_str(), FALSE, FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE);
    HANDLE hs[2] = { g_wake, dir };
    DWORD count = dir == INVALID_HANDLE_VALUE ? 1 : 2;

    while (!g_stop) {
        ULONGLONG now = GetTickCount64();
        // One tiny file-time check per second; the database itself is opened only after a change.
        ULONGLONG stamp = fileStamp(g_db) * 3 + fileStamp(g_db + L"-wal");
        if (stamp != lastStamp || !g_primed || (retryAt && now >= retryAt)) {
            if (stamp != lastStamp || now >= retryAt) {
                lastStamp = stamp;
                retryAt = checkDb() ? 0 : now + 5000;
            }
        }
        if (InterlockedExchange(&g_latest, 0)) sendLatest();
        if (now - lastHookCheck > 10000) { lastHookCheck = now; hookShell(); }

        DWORD wait = 1000;
        for (size_t i = 0; i < g_pending.size();) {
            now = GetTickCount64();
            if (now >= g_pending[i].second) {
                HWND h = g_pending[i].first;
                g_pending.erase(g_pending.begin() + i);
                readPopup(h);
            } else { wait = std::min<DWORD>(wait, (DWORD)(g_pending[i].second - now)); i++; }
        }
        DWORD r = MsgWaitForMultipleObjects(count, hs, FALSE, wait, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0 + 1 && count == 2) {
            Sleep(120);  // let a burst of writes finish
            if (!FindNextChangeNotification(dir)) count = 1;
        }
        MSG m;
        while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    if (dir != INVALID_HANDLE_VALUE) FindCloseChangeNotification(dir);
    unhook();
    g_pending.clear();
    if (g_uia) { g_uia->Release(); g_uia = 0; }
    dropSnapshot();
    SYS("ole32.dll", CoUninitialize)();
    return 0;
}

void notifyStart(HWND target) {
    if (g_thread) return;
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    g_target = target;
    g_stop = 0; g_latest = 0;
    g_dbOk = g_hookOk = false;
    g_dbText = g_hookText = L"Starting...";
    g_wake = CreateEventW(0, FALSE, FALSE, 0);
    g_thread = CreateThread(0, 0, worker, 0, 0, 0);
}

void notifyStop() {
    if (!g_thread) return;
    InterlockedExchange(&g_stop, 1);
    SetEvent(g_wake);
    WaitForSingleObject(g_thread, 2000);
    CloseHandle(g_thread); CloseHandle(g_wake);
    g_thread = g_wake = 0;
}

void notifyLatest() {
    if (!g_thread) { return; }
    InterlockedExchange(&g_latest, 1);
    SetEvent(g_wake);
}
