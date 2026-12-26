// Shows and controls whatever is playing (Spotify, a browser, any app Windows lists in its own media controls).
// One background thread, asleep until Windows reports a change or a button is pressed.
#include "app.h"
#include <objbase.h>
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>
#include <stdlib.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <uiautomation.h>

// ---------------------------------------------------------------- Windows.Media.Control, declared by hand
// Only the parts used here, so the app builds with any SDK or MinGW version. The order of the methods must match Windows.
#define M(name) virtual HRESULT STDMETHODCALLTYPE name
#define SKIP(n) M(skip##n)() = 0;

struct AsyncOp : IInspectable { SKIP(1) SKIP(2) M(GetResults)(void** r) = 0; };
struct AsyncInfo : IInspectable { SKIP(1) M(get_Status)(int* s) = 0; };
struct StreamRef : IInspectable { M(OpenReadAsync)(AsyncOp** op) = 0; };
struct Controls : IInspectable {
    M(get_IsPlayEnabled)(boolean*) = 0;
    M(get_IsPauseEnabled)(boolean*) = 0;
    SKIP(1) SKIP(2) SKIP(3) SKIP(4)
    M(get_IsNextEnabled)(boolean*) = 0;
    M(get_IsPreviousEnabled)(boolean*) = 0;
    SKIP(5) SKIP(6)
    M(get_IsPlayPauseToggleEnabled)(boolean*) = 0;
    SKIP(7) SKIP(8) SKIP(9)
    M(get_IsPlaybackPositionEnabled)(boolean*) = 0;
};
struct Timeline : IInspectable {  // times in 100 ns units
    M(get_StartTime)(INT64*) = 0;
    M(get_EndTime)(INT64*) = 0;
    SKIP(1) SKIP(2)
    M(get_Position)(INT64*) = 0;
    M(get_LastUpdatedTime)(INT64*) = 0;
};
struct PlaybackInfo : IInspectable { M(get_Controls)(Controls**) = 0; M(get_PlaybackStatus)(int*) = 0; };
struct Properties : IInspectable {
    M(get_Title)(HSTRING*) = 0;
    SKIP(1)
    M(get_AlbumArtist)(HSTRING*) = 0;
    M(get_Artist)(HSTRING*) = 0;
    SKIP(2) SKIP(3) SKIP(4) SKIP(5) SKIP(6)
    M(get_Thumbnail)(StreamRef**) = 0;
};
struct Session : IInspectable {
    M(get_Id)(HSTRING*) = 0;
    M(TryGetMediaPropertiesAsync)(AsyncOp**) = 0;
    M(GetTimelineProperties)(Timeline**) = 0;
    M(GetPlaybackInfo)(PlaybackInfo**) = 0;
    SKIP(3) SKIP(4) SKIP(5) SKIP(6) SKIP(7) SKIP(8)
    M(TrySkipNextAsync)(AsyncOp**) = 0;
    M(TrySkipPreviousAsync)(AsyncOp**) = 0;
    SKIP(9) SKIP(10)
    M(TryTogglePlayPauseAsync)(AsyncOp**) = 0;
    SKIP(11) SKIP(12) SKIP(13)
    M(TryChangePlaybackPositionAsync)(INT64, AsyncOp**) = 0;
    M(add_TimelinePropertiesChanged)(IUnknown*, INT64*) = 0;
    M(remove_TimelinePropertiesChanged)(INT64) = 0;
    M(add_PlaybackInfoChanged)(IUnknown*, INT64*) = 0;
    M(remove_PlaybackInfoChanged)(INT64) = 0;
    M(add_MediaPropertiesChanged)(IUnknown*, INT64*) = 0;
    M(remove_MediaPropertiesChanged)(INT64) = 0;
};
struct SessionList : IInspectable { M(GetAt)(UINT32, Session**) = 0; M(get_Size)(UINT32*) = 0; };
struct Manager : IInspectable {
    M(GetCurrentSession)(Session**) = 0;
    M(GetSessions)(SessionList**) = 0;
    M(add_CurrentSessionChanged)(IUnknown*, INT64*) = 0;
    M(remove_CurrentSessionChanged)(INT64) = 0;
    M(add_SessionsChanged)(IUnknown*, INT64*) = 0;
    M(remove_SessionsChanged)(INT64) = 0;
};
struct ManagerStatics : IInspectable { M(RequestAsync)(AsyncOp**) = 0; };
#undef SKIP

static const GUID ID_ManagerStatics = { 0x2050c4ee, 0x11a0, 0x57de, { 0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45 } };
static const GUID ID_AsyncInfo = { 0x00000036, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID ID_Agile = { 0x94ea2b94, 0xe9cc, 0x49e0, { 0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90 } };
static const GUID ID_OnPlayback = { 0x2bdf1426, 0xd41f, 0x5896, { 0x89, 0x7f, 0xef, 0xc0, 0xb0, 0xfa, 0x73, 0x92 } };
static const GUID ID_OnProperties = { 0x0f2ce2b7, 0xafa7, 0x5ed0, { 0x8c, 0xb6, 0x8c, 0x40, 0xcf, 0x9b, 0x3a, 0x5f } };
static const GUID ID_OnTimeline = { 0xe8bf62af, 0xfac1, 0x5fff, { 0x90, 0x53, 0x0b, 0xf1, 0x91, 0xae, 0x77, 0x7e } };
static const GUID ID_OnCurrent = { 0x228bd0ed, 0x1fa2, 0x5e9b, { 0xa6, 0xec, 0x42, 0x56, 0x61, 0x73, 0x10, 0x3b } };

static const GUID ID_OnSessions = { 0x2e2a8630, 0xdc8c, 0x530a, { 0x97, 0x46, 0xbc, 0x98, 0x4d, 0x4b, 0x02, 0x9e } };

// ---------------------------------------------------------------- state
static HWND g_target;
static HANDLE g_thread, g_wake;       // g_wake is never closed: a late Windows event may still signal it
static volatile LONG g_stop, g_switched, g_current, g_newSong, g_cmd[MC_COUNT];
static volatile LONG64 g_seek = -1;   // requested position in ms, -1 = none

template <class T> static void drop(T*& p) { if (p) { p->Release(); p = 0; } }

// Windows calls this from its own threads; it only wakes the worker.
struct Handler final : IUnknown {
    const GUID id; volatile LONG* const flag; volatile LONG refs = 1;
    Handler(const GUID& i, volatile LONG* f) : id(i), flag(f) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** o) override {
        if (IsEqualGUID(r, id) || IsEqualGUID(r, IID_IUnknown) || IsEqualGUID(r, ID_Agile)) { *o = this; AddRef(); return S_OK; }
        *o = 0;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { LONG n = InterlockedDecrement(&refs); if (!n) delete this; return n; }
    virtual HRESULT STDMETHODCALLTYPE Invoke(IInspectable*, IInspectable*) {
        if (flag) InterlockedExchange(flag, 1);
        SetEvent(g_wake);
        return S_OK;
    }
};

// Waits for an async call and returns its result, or 0.
template <class T> static T* finish(AsyncOp* op) {
    if (!op) return 0;
    AsyncInfo* info = 0;
    void* r = 0;
    int st = 0;
    if (SUCCEEDED(op->QueryInterface(ID_AsyncInfo, (void**)&info)) && info) {
        for (ULONGLONG t = GetTickCount64(); SUCCEEDED(info->get_Status(&st)) && st == 0 && !g_stop && GetTickCount64() - t < 3000;) Sleep(4);
        info->Release();
    }
    if (st != 1 || FAILED(op->GetResults(&r))) r = 0;
    op->Release();
    return (T*)r;
}

static wstr take(HSTRING h) {
    UINT32 n = 0;
    const wchar_t* p = SYS("combase.dll", WindowsGetStringRawBuffer)(h, &n);
    wstr s(p ? p : L"", n);
    SYS("combase.dll", WindowsDeleteString)(h);
    for (auto& c : s) if (c < 32) c = ' ';
    return s.size() > 300 ? s.substr(0, 300) : s;
}

static Manager* openManager() {
    auto get = SYS("combase.dll", RoGetActivationFactory);
    auto make = SYS("combase.dll", WindowsCreateStringReference);
    static const wchar_t name[] = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
    HSTRING_HEADER hd; HSTRING h = 0;
    ManagerStatics* st = 0;
    AsyncOp* op = 0;
    if (!get || !make || FAILED(make(name, ARRAYSIZE(name) - 1, &hd, &h)) || FAILED(get(h, ID_ManagerStatics, (void**)&st)) || !st) return 0;
    if (FAILED(st->RequestAsync(&op))) op = 0;
    st->Release();
    return finish<Manager>(op);
}

static void readCover(StreamRef* ref, std::vector<uint8_t>& out) {
    AsyncOp* op = 0;
    if (FAILED(ref->OpenReadAsync(&op))) return;
    IInspectable* src = finish<IInspectable>(op);
    if (!src) return;
    auto wrap = (HRESULT(WINAPI*)(IUnknown*, REFIID, void**))sysProc(L"shcore.dll", "CreateStreamOverRandomAccessStream");
    IStream* s = 0;
    if (wrap && SUCCEEDED(wrap(src, IID_IStream, (void**)&s)) && s) {
        const size_t LIMIT = 16 << 20, STEP = 64 << 10;
        for (ULONG n = 1; n && out.size() < LIMIT;) {
            size_t at = out.size();
            out.resize(at + STEP);
            n = 0;
            if (FAILED(s->Read(&out[at], (ULONG)STEP, &n))) { out.clear(); break; }
            out.resize(at + n);
        }
        if (out.size() >= LIMIT) out.clear();
        s->Release();
    }
    src->Release();
}

// Title, artist and cover. Only read when they changed: the cover can be large and position reports come often.
static void readSong(Session* s, Media& m) {
    AsyncOp* op = 0;
    if (FAILED(s->TryGetMediaPropertiesAsync(&op))) op = 0;
    if (Properties* p = finish<Properties>(op)) {
        HSTRING h = 0;
        if (SUCCEEDED(p->get_Title(&h))) m.title = take(h);
        h = 0;
        if (SUCCEEDED(p->get_Artist(&h))) m.artist = take(h);
        h = 0;
        if (m.artist.empty() && SUCCEEDED(p->get_AlbumArtist(&h))) m.artist = take(h);
        StreamRef* r = 0;
        if (SUCCEEDED(p->get_Thumbnail(&r)) && r) { readCover(r, m.cover); r->Release(); }
        p->Release();
    }
}

// Apps report their position only now and then, so it is carried forward from the last report.
struct Clockwork { INT64 raw = -1, stamp = -1, start = 0; };
static void readTimeline(Session* s, const Media& last, Clockwork& k, Media& m) {
    Timeline* t = 0;
    m.at = GetTickCount64();
    if (FAILED(s->GetTimelineProperties(&t)) || !t) return;
    INT64 a = 0, b = 0, p = 0, u = 0;
    t->get_StartTime(&a); t->get_EndTime(&b); t->get_Position(&p); t->get_LastUpdatedTime(&u);
    t->Release();
    if (b <= a) { k = Clockwork(); return; }
    m.length = (b - a) / 10000;
    k.start = a;
    if (p != k.raw || u != k.stamp) {
        k.raw = p; k.stamp = u;
        FILETIME f;
        GetSystemTimeAsFileTime(&f);
        INT64 age = (((INT64)f.dwHighDateTime << 32 | f.dwLowDateTime) - u) / 10000;
        m.pos = (p - a) / 10000 + (m.playing && age > 0 && age < m.length ? age : 0);
    } else m.pos = last.now();
    m.pos = m.pos < 0 ? 0 : m.pos > m.length ? m.length : m.pos;
}

enum { ST_CLOSED = 0, ST_PLAYING = 4 };
static int statusOf(Session* s) {
    PlaybackInfo* pi = 0;
    int st = ST_CLOSED;
    if (!s || FAILED(s->GetPlaybackInfo(&pi)) || !pi) return st;
    pi->get_PlaybackStatus(&st);
    pi->Release();
    return st;
}

// Every app Windows lists right now. The caller releases the sessions.
struct Found { Session* s; wstr id; int status; bool current; };
static void listSessions(Manager* mgr, std::vector<Found>& out) {
    SessionList* v = 0;
    Session* now = 0;
    if (FAILED(mgr->GetSessions(&v)) || !v) return;
    if (FAILED(mgr->GetCurrentSession(&now))) now = 0;
    UINT32 n = 0;
    v->get_Size(&n);
    for (UINT32 i = 0; i < n; i++) {
        Session* s = 0;
        HSTRING h = 0;
        if (FAILED(v->GetAt(i, &s)) || !s) continue;
        wstr id;
        if (SUCCEEDED(s->get_Id(&h))) id = take(h);
        out.push_back({ s, id, statusOf(s), s == now });
    }
    drop(now);
    v->Release();
}

static bool readSession(Session* s, Media& m) {
    PlaybackInfo* pi = 0;
    if (!s || FAILED(s->GetPlaybackInfo(&pi)) || !pi) return false;
    int st = 0;
    Controls* c = 0;
    pi->get_PlaybackStatus(&st);
    if (SUCCEEDED(pi->get_Controls(&c)) && c) {
        boolean seek = 0, play = 0, pause = 0, both = 0, next = 0, prev = 0;
        c->get_IsPlayEnabled(&play); c->get_IsPauseEnabled(&pause); c->get_IsPlayPauseToggleEnabled(&both);
        c->get_IsNextEnabled(&next); c->get_IsPreviousEnabled(&prev); c->get_IsPlaybackPositionEnabled(&seek);
        m.canToggle = both || play || pause; m.canNext = next; m.canPrev = prev; m.canSeek = seek;
        c->Release();
    }
    pi->Release();
    if (st == 0) return false;  // closed
    m.active = true;
    m.playing = st == 4;
    return true;
}

static void run(Session* s, int c) {
    AsyncOp* op = 0;
    HRESULT hr = c == MC_PREV ? s->TrySkipPreviousAsync(&op) : c == MC_NEXT ? s->TrySkipNextAsync(&op) : s->TryTogglePlayPauseAsync(&op);
    if (SUCCEEDED(hr)) drop(op);  // no need to wait: Windows reports the change
}

static bool seek(Session* s, INT64 to) {
    AsyncOp* op = 0;
    bool ok = SUCCEEDED(s->TryChangePlaybackPositionAsync(to, &op));
    if (ok) drop(op);
    return ok;
}

// ---------------------------------------------------------------- several tabs in one browser
// A browser reports only one of its tabs to Windows: the last one that made a sound. It stays on that tab after the video
// there is paused, while the music in the other tab plays on unreported.
static bool isBrowser(const wstr& id) {
    bool hex = id.size() == 16;  // Firefox uses a number made from its folder
    for (wchar_t c : id) if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) hex = false;
    if (hex) return true;
    wstr low = id;
    for (auto& c : low) if (c >= 'A' && c <= 'Z') c += 32;
    for (auto n : { L"firefox", L"chrome", L"msedge", L"brave", L"opera", L"vivaldi" }) if (low.find(n) != wstr::npos) return true;
    return false;
}

// The site names no artist, as with a clip in a timeline. Chrome fills in the site's address.
static bool noArtist(const Media& m) {
    return m.artist.empty() || (m.artist.find(L'.') != wstr::npos && m.artist.find(L' ') == wstr::npos);
}

// The tabs themselves tell which one still plays. Firefox marks a sounding tab with a button, which screen readers can see,
// so it is read the same way. Of other browsers only the window titles are known.
struct Tab { wstr id, title; int sound; };  // sound: 1 yes, 0 no, -1 unknown
struct Tabs { std::vector<Tab> all; bool blind = false; };  // blind: a window did not show its tabs, such as in full screen

static wstr takeText(BSTR b) {
    wstr s = b ? wstr(b, SYS("oleaut32.dll", SysStringLen)(b)) : wstr();
    if (b) SYS("oleaut32.dll", SysFreeString)(b);
    return s;
}

static IUIAutomationCondition* where(IUIAutomation* ui, PROPERTYID what, const wchar_t* text, int number = 0) {
    VARIANT v = {};
    if (text) { v.vt = VT_BSTR; v.bstrVal = SYS("oleaut32.dll", SysAllocString)(text); } else { v.vt = VT_I4; v.lVal = number; }
    IUIAutomationCondition* c = 0;
    if (FAILED(ui->CreatePropertyCondition(what, v, &c))) c = 0;
    if (text) SYS("oleaut32.dll", SysFreeString)(v.bstrVal);
    return c;
}

static IUIAutomationElement* findOne(IUIAutomationElement* in, TreeScope scope, IUIAutomationCondition* c) {
    IUIAutomationElement* e = 0;
    return in && c && SUCCEEDED(in->FindFirst(scope, c, &e)) ? e : 0;
}

struct TabReader {
    IUIAutomation* ui = 0;
    IUIAutomationCondition *isStrip = 0, *isBar = 0, *isTab = 0, *isTabSound = 0, *isAppSound = 0;
    bool tried = false;
    void open() {
        if (tried) return;
        tried = true;
        auto create = SYS("ole32.dll", CoCreateInstance);
        IUIAutomation2* two = 0;
        if (!create || FAILED(create(__uuidof(CUIAutomation8), 0, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation2), (void**)&two)) || !two) return;
        two->put_ConnectionTimeout(1000); two->put_TransactionTimeout(1000);  // a browser that hangs must not hold us up
        ui = two;
        isStrip = where(ui, UIA_AutomationIdPropertyId, L"TabsToolbar");
        isBar = where(ui, UIA_AutomationIdPropertyId, L"nav-bar");
        isTab = where(ui, UIA_ControlTypePropertyId, 0, UIA_TabItemControlTypeId);
        isTabSound = where(ui, UIA_AutomationIdPropertyId, L"main-button");  // the only button in a tab with this id
        isAppSound = where(ui, UIA_AutomationIdPropertyId, L"taskbar-tabs-audio");
    }
    void close() { drop(isStrip); drop(isBar); drop(isTab); drop(isTabSound); drop(isAppSound); drop(ui); }

    void firefox(HWND h, const wstr& title, Tabs& out) {
        IUIAutomationElement *win = 0, *strip = 0, *bar = 0;
        IUIAutomationElementArray* list = 0;
        int n = 0;
        if (!ui || FAILED(ui->ElementFromHandle(h, &win))) win = 0;
        strip = findOne(win, TreeScope_Children, isStrip);
        if (strip && SUCCEEDED(strip->FindAll(TreeScope_Descendants, isTab, &list)) && list) list->get_Length(&n);
        for (int i = 0; i < n; i++) {
            IUIAutomationElement* t = 0;
            BSTR name = 0; SAFEARRAY* run = 0; int* part = 0;
            if (FAILED(list->GetElement(i, &t)) || !t) continue;
            t->get_CurrentName(&name);
            Tab tab = { L"", takeText(name), 0 };
            if (SUCCEEDED(t->GetRuntimeId(&run)) && run) {
                if (SUCCEEDED(SYS("oleaut32.dll", SafeArrayAccessData)(run, (void**)&part))) {
                    for (ULONG k = 0; k < run->rgsabound[0].cElements; k++) tab.id += std::to_wstring(part[k]) + L".";
                    SYS("oleaut32.dll", SafeArrayUnaccessData)(run);
                }
                SYS("oleaut32.dll", SafeArrayDestroy)(run);
            }
            IUIAutomationElement* snd = findOne(t, TreeScope_Descendants, isTabSound);
            tab.sound = snd != 0;
            drop(snd); drop(t);
            out.all.push_back(tab);
        }
        if (!n) {
            // A site opened as an app has a window of its own, without tabs.
            if (!strip) bar = findOne(win, TreeScope_Children, isBar);
            if (bar) {
                IUIAutomationElement* snd = findOne(bar, TreeScope_Descendants, isAppSound);
                out.all.push_back({ std::to_wstring((size_t)h), title, snd != 0 });
                drop(snd);
            } else out.blind = true;
        }
        drop(list); drop(bar); drop(strip); drop(win);
    }

    void read(Tabs& out) {
        open();
        std::vector<HWND> wins;
        EnumWindows([](HWND h, LPARAM l) -> BOOL { if (IsWindowVisible(h)) ((std::vector<HWND>*)l)->push_back(h); return TRUE; }, (LPARAM)&wins);
        for (HWND h : wins) {
            wchar_t cls[64] = L"", name[512] = L"";
            GetClassNameW(h, cls, 64);
            bool ff = !lstrcmpW(cls, L"MozillaWindowClass");
            if (!ff && lstrcmpW(cls, L"Chrome_WidgetWin_1")) continue;
            GetWindowTextW(h, name, 512);
            if (!name[0]) continue;
            if (ff) firefox(h, name, out); else out.all.push_back({ std::to_wstring((size_t)h), name, -1 });
        }
    }
};

// Lower case, with everything that is not a letter or digit as one space, and without a leading counter such as "(3)".
static wstr plainText(const wstr& s) {
    size_t i = 0;
    if (!s.empty() && s[0] == '(') { while (++i < s.size() && s[i] >= '0' && s[i] <= '9') {} i = i > 1 && i < s.size() && s[i] == ')' ? i + 1 : 0; }
    wstr o;
    for (; i < s.size(); i++) {
        wchar_t c = s[i];
        if (IsCharAlphaNumericW(c) || (c > 0x2FFF && c < 0xFE00)) o += (wchar_t)(size_t)CharLowerW((LPWSTR)(size_t)c);
        else if (!o.empty() && o.back() != ' ') o += L' ';
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}
static bool tabShows(const Tab& t, const wstr& song) {
    wstr a = plainText(t.title), b = plainText(song);
    return !b.empty() && a.compare(0, b.size(), b) == 0 && (a.size() == b.size() || a[b.size()] == ' ');
}
static const Tab* tabOf(const Tabs& tabs, const wstr& song) {
    const Tab* best = 0;
    for (auto& t : tabs.all) if (tabShows(t, song) && (!best || t.sound > best->sound)) best = &t;
    return best;
}

static const wchar_t* const MUSIC_SITES[] = { L"YouTube Music", L"Spotify", L"SoundCloud", L"Deezer", L"TIDAL", L"Apple Music", L"Bandcamp" };
static bool isMusicSite(const Tab* t) {
    if (t) for (auto n : MUSIC_SITES) if (t->title.find(n) != wstr::npos) return true;
    return false;
}

// "(2) Some Song | YouTube Music - YouTube Music in Me - Mozilla Firefox" (with long dashes) -> "Some Song", or nothing
// when the tab names no song.
static wstr songIn(const wstr& title) {
    wstr s = title;
    size_t p = s.find(L" \x2014 ");
    if (p != wstr::npos) s.resize(p);
    if (!s.empty() && s[0] == '(' && (p = s.find(L") ")) != wstr::npos && p < 6) s.erase(0, p + 2);
    for (auto n : { L"YouTube Music", L"YouTube", L"Spotify", L"SoundCloud", L"Deezer", L"TIDAL", L"Apple Music", L"Bandcamp" }) {
        size_t k = wcslen(n);
        if (s == n) return L"";
        if (s.size() > k + 3 && s.compare(s.size() - k, k, n) == 0 && (s.compare(s.size() - k - 3, 3, L" | ") == 0 || s.compare(s.size() - k - 3, 3, L" - ") == 0)) return s.substr(0, s.size() - k - 3);
    }
    return s;
}

// Is this PC making any sound right now?
static bool soundNow() {
    auto create = SYS("ole32.dll", CoCreateInstance);
    IMMDeviceEnumerator* en = 0; IMMDevice* dev = 0; IAudioMeterInformation* mi = 0;
    float peak = 1;  // cannot tell: assume yes
    if (create && SUCCEEDED(create(__uuidof(MMDeviceEnumerator), 0, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) && en &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev &&
        SUCCEEDED(dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, 0, (void**)&mi)) && mi && FAILED(mi->GetPeakValue(&peak))) peak = 1;
    drop(mi); drop(dev); drop(en);
    return peak > .00001f;
}

// ---------------------------------------------------------------- worker
static DWORD WINAPI worker(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    SYS("ole32.dll", CoInitializeEx)(0, COINIT_MULTITHREADED);
    Handler *onCurrent = new Handler(ID_OnCurrent, &g_current), *onSessions = new Handler(ID_OnSessions, &g_switched), *onPlayback = new Handler(ID_OnPlayback, 0), *onProps = new Handler(ID_OnProperties, &g_newSong), *onTimeline = new Handler(ID_OnTimeline, 0);
    Manager* mgr = 0;
    Session* cur = 0;
    INT64 tCurrent = 0, tSessions = 0, tPlayback = 0, tProps = 0, tTimeline = 0;
    auto leave = [&] {
        if (!cur) return;
        if (tPlayback) cur->remove_PlaybackInfoChanged(tPlayback);
        if (tProps) cur->remove_MediaPropertiesChanged(tProps);
        if (tTimeline) cur->remove_TimelinePropertiesChanged(tTimeline);
        tPlayback = tProps = tTimeline = 0;
        drop(cur);
    };
    Media last, props;  // props = song details as last read
    Clockwork clock;
    wstr song;
    ULONGLONG gone = 0, bare = 0;  // since when the session, or its cover, is missing
    // The clock stays with the app it shows for as long as that app plays, even when another one starts (a short video
    // during music). It moves on once the song has been paused for a while or its app is gone.
    wstr curId;
    ULONGLONG idle = 0, lost = 0;  // since when the shown app is not playing, or is missing
    // Paused with our own button: stay, so the same button can resume it, until something else starts after that.
    bool hold = false;
    ULONGLONG holdFrom = 0;
    // Another tab took over the browser's report while this song was playing: keep showing the song.
    Media steady;         // the last song with real details, as reported
    bool kept = false;    // steady is on screen instead of the report
    TabReader reader;
    wstr home;            // the tab that plays it, once found
    wstr other;           // what the browser reports meanwhile
    int homeSound = -1;
    ULONGLONG keptFrom = 0, quiet = 0, moved = 0, looked = 0;  // since when: kept, its tab is silent, its tab names another song; last look
    ULONGLONG doubt = 0;  // since when it has no artist, yet offers other songs
    ULONGLONG odd = 0, heard = 0, ended = 0, busy = 0;  // since when: its details do not fit, last sound, it is over, it is over and the other tab plays
    auto follow = [&](const Found* f) {
        leave();
        steady = Media();
        kept = false;
        odd = doubt = 0;
        curId.clear();
        if (f) { cur = f->s; cur->AddRef(); curId = f->id; }
        clock = Clockwork();
        idle = lost = 0;
        InterlockedExchange(&g_newSong, 1);
        if (!cur) return;
        if (FAILED(cur->add_PlaybackInfoChanged(onPlayback, &tPlayback))) tPlayback = 0;
        if (FAILED(cur->add_MediaPropertiesChanged(onProps, &tProps))) tProps = 0;
        if (FAILED(cur->add_TimelinePropertiesChanged(onTimeline, &tTimeline))) tTimeline = 0;
    };
    // Decides which app to show. Returns how long until it wants to look again.
    auto choose = [&]() -> DWORD {
        bool other = InterlockedExchange(&g_current, 0) != 0, changed = InterlockedExchange(&g_switched, 0) || other;
        int st = statusOf(cur);
        if (kept && st != ST_CLOSED) st = steady.playing ? ST_PLAYING : 5;  // 5 = paused
        ULONGLONG now = GetTickCount64();
        if (st == ST_PLAYING) { idle = 0; if (now - holdFrom > 2000) hold = false; }
        if (st == ST_PLAYING && !changed && !lost) return 30000;

        std::vector<Found> all;
        listSessions(mgr, all);
        const Found *same = 0, *playing = 0, *any = 0;
        bool here = false;
        for (auto& f : all) {
            if (f.s == cur) { here = true; continue; }
            if (f.status == ST_CLOSED) continue;
            if (f.id == curId && (!same || f.status == ST_PLAYING)) same = &f;
            if (f.status == ST_PLAYING && (!playing || f.current)) playing = &f;
            if (!any || f.current) any = &f;
        }
        DWORD again = 30000;
        if (!cur) { if (any) { hold = false; follow(playing ? playing : any); } }
        else if (!here && same) follow(same);  // the same app opened a new session
        else if (!here || st == ST_CLOSED) {
            // Browsers drop their session for a moment between two songs: give it time to come back.
            if (!lost) lost = now;
            if (now - lost < 1500) again = 300;
            else if (any || !here) { hold = false; follow(playing ? playing : any); }
            else again = 2000;
        } else {
            lost = 0;
            if (st != ST_PLAYING) {
                if (!idle) idle = now;
                if (hold && (!playing || (other && now - holdFrom > 2000))) hold = false;
                if (playing && !hold && now - idle >= 4000) follow(playing);
                else if (all.size() > 1) again = playing && !hold ? (DWORD)(4000 - (now - idle)) + 20 : 2000;
            }
        }
        for (auto& f : all) f.s->Release();
        return again;
    };
    InterlockedExchange(&g_switched, 1);

    while (!g_stop) {
        DWORD wait = 30000;  // safety net only; normally an event arrives first
        if (!mgr) {
            mgr = openManager();
            if (mgr && FAILED(mgr->add_CurrentSessionChanged(onCurrent, &tCurrent))) tCurrent = 0;
            if (mgr && FAILED(mgr->add_SessionsChanged(onSessions, &tSessions))) tSessions = 0;
        }
        for (int c = 0; c < MC_COUNT; c++) for (LONG n = InterlockedExchange(&g_cmd[c], 0); n > 0 && cur && !kept; n--) {  // kept: a button would reach the other tab
            if (c == MC_TOGGLE) { hold = last.playing; holdFrom = GetTickCount64(); }
            run(cur, c);
            idle = 0;  // give the song time to react before looking elsewhere
        }
        LONG64 to = InterlockedExchange64(&g_seek, -1);
        if (to >= 0 && cur && !kept && seek(cur, to * 10000 + clock.start)) { last.pos = to; last.at = GetTickCount64(); }
        DWORD again = mgr ? choose() : 30000;  // after the buttons: they belong to the song on screen

        Media m;
        ULONGLONG now = GetTickCount64();
        bool ok = readSession(cur, m), post = true;
        if (ok) {
            if (InterlockedExchange(&g_newSong, 0)) { props = Media(); readSong(cur, props); }
            m.title = props.title; m.artist = props.artist; m.cover = props.cover;
            // With its tab in sight the tab tells when the song is over. Without, what plays next is unknown.
            if (kept && home.empty()) {
                if (!steady.length || steady.now() < steady.length) ended = 0;
                else if (!ended) ended = now;
                if (!ended || !m.playing) busy = 0;
                else if (!busy) busy = now;
                if ((busy && now - busy > 3000) || (ended && now - ended > 90000)) { kept = false; steady = Media(); clock = Clockwork(); }
            }
            readTimeline(cur, last, clock, m);
            if (!m.title.empty() && isBrowser(curId)) {
                if (m.title == steady.title) {
                    // The new tab's length and buttons can arrive before its title, so a change must last before it counts.
                    bool fits = llabs(m.length - steady.length) < 15000 && m.canNext == steady.canNext && m.canPrev == steady.canPrev;
                    if (!fits && !odd) odd = now;
                    if (fits || now - odd >= 1500) { steady = m; odd = 0; }
                    else if (again > 400) again = 400;
                    kept = false;
                    doubt = 0;
                } else {
                    // The buttons can also arrive after the title: for a moment they are still those of the song before.
                    bool unnamed = noArtist(m), more = m.canNext || m.canPrev;
                    if (!unnamed || !more) doubt = 0;
                    else if (!doubt) doubt = now;
                    if (doubt && again > 400) again = 400;
                    bool real = !unnamed || (doubt && now - doubt >= 1500), start = !kept && steady.playing, take = false;
                    if (start) { heard = keptFrom = now; ended = busy = quiet = moved = looked = 0; home.clear(); homeSound = -1; }
                    if (kept && m.title != other) { keptFrom = now; looked = 0; }  // look at once
                    other = m.title;
                    if ((start || kept) && now - looked >= (now - keptFrom < 2500 ? 250u : 900u)) {
                        looked = now;
                        Tabs tabs;
                        reader.read(tabs);
                        const Tab *mine = 0, *theirs = tabOf(tabs, m.title);
                        if (home.empty()) { if ((mine = tabOf(tabs, steady.title)) != 0) home = mine->id; }
                        else for (auto& t : tabs.all) if (t.id == home) mine = &t;
                        if (mine) {
                            homeSound = mine->sound;
                            if (homeSound) quiet = 0; else if (!quiet) quiet = now;
                            // The same tab went on to the reported song, music started during a video, or the song was paused in its tab.
                            if (tabShows(*mine, m.title) || (theirs && theirs != mine && isMusicSite(theirs) && !isMusicSite(mine))) take = true;
                            else if (quiet && now - quiet >= 4000 && m.playing) take = true;
                            else if (homeSound > 0 && !tabShows(*mine, steady.title) && !songIn(mine->title).empty()) {
                                // The next song in a tab that is not reported: only its name is known.
                                if (!moved) moved = now;
                                if (now - moved >= 800) {
                                    steady = Media();
                                    steady.active = steady.playing = true;
                                    steady.title = songIn(mine->title);
                                    steady.at = GetTickCount64();
                                    moved = 0;
                                }
                            } else moved = 0;
                        } else if (!home.empty()) { if (!tabs.blind) take = true; }  // its tab was closed
                        else if (real && (theirs || !tabs.blind || now - keptFrom > 2000)) take = true;
                    }
                    if (take || (!start && !kept)) {
                        if (real) steady = m; else steady = Media();
                        kept = false; odd = 0;
                    } else kept = true;
                }
            }
            if (kept) {
                bool on = homeSound >= 0 ? !quiet : true;
                if (homeSound < 0) { if (soundNow()) heard = now; on = now - heard < 3000; }  // silence: paused in its own tab
                if (on != steady.playing) { steady.pos = steady.now(); steady.at = GetTickCount64(); steady.playing = on; }
                if (homeSound > 0 && steady.length && steady.now() >= steady.length) {  // played again: the time is unknown
                    if (!ended) ended = now; else if (now - ended > 4000) steady.length = steady.pos = 0;
                } else if (homeSound >= 0) ended = 0;
                m = steady;
                m.pos = steady.now(); m.at = GetTickCount64();
                m.canToggle = m.canPrev = m.canNext = m.canSeek = false;
                DWORD look = homeSound < 0 || now - keptFrom < 2500 ? 300 : 1000;
                if (again > look) again = look;
            }
        } else if (gone && now - gone >= 1500) { kept = false; steady = Media(); }
        if (g_stop) break;
        // Browsers drop the session, the title or the cover for a moment between two songs. Hold the old picture instead of flickering.
        if (!ok || m.title.empty()) {
            if (!gone) gone = now;
            if (last.active && now - gone < 1500) { post = false; wait = 300; }
            else if (ok) m.title = L"Unknown title";
            else m = Media();
        } else gone = 0;
        if (post && m.active) {
            wstr id = m.title + L"\x1f" + m.artist;
            if (!m.cover.empty()) bare = 0;
            else if (!bare || id != song) bare = now;
            if (bare && now - bare < 2000) { m.cover = last.cover; wait = 400; }
            song = id;
        }
        if (post && (m.active != last.active || m.playing != last.playing || m.canToggle != last.canToggle || m.canPrev != last.canPrev ||
                     m.canNext != last.canNext || m.title != last.title || m.artist != last.artist || m.cover != last.cover ||
                     m.canSeek != last.canSeek || m.length != last.length || llabs(m.pos - last.now()) > 700)) {
            last = m;
            Media* out = new Media(m);
            if (!PostMessageW(g_target, WM_APP_MEDIA, 0, (LPARAM)out)) delete out;
        }
        if (wait != 30000) InterlockedExchange(&g_newSong, 1);  // something was missing: read it again
        if (again < wait) wait = again;
        if (WaitForSingleObject(g_wake, wait) == WAIT_TIMEOUT && wait == 30000) InterlockedExchange(&g_switched, 1);
    }
    leave();
    reader.close();
    if (mgr && tCurrent) mgr->remove_CurrentSessionChanged(tCurrent);
    if (mgr && tSessions) mgr->remove_SessionsChanged(tSessions);
    drop(mgr);
    drop(onCurrent); drop(onSessions); drop(onPlayback); drop(onProps); drop(onTimeline);
    SYS("ole32.dll", CoUninitialize)();
    return 0;
}

void mediaStart(HWND target) {
    if (g_thread) return;
    if (!g_wake) g_wake = CreateEventW(0, FALSE, FALSE, 0);
    g_target = target;
    g_stop = 0;
    for (auto& c : g_cmd) c = 0;
    g_seek = -1;
    g_thread = CreateThread(0, 0, worker, 0, 0, 0);
}

void mediaStop() {
    if (!g_thread) return;
    InterlockedExchange(&g_stop, 1);
    SetEvent(g_wake);
    WaitForSingleObject(g_thread, 3000);
    CloseHandle(g_thread);
    g_thread = 0;
}

void mediaCommand(int c) {
    if (!g_thread) return;
    InterlockedIncrement(&g_cmd[c]);
    SetEvent(g_wake);
}

void mediaSeek(int64_t ms) {
    if (!g_thread) return;
    InterlockedExchange64(&g_seek, ms);
    SetEvent(g_wake);
}
