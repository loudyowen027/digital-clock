// Portable Desktop - shared declarations
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <stdint.h>
#include <string>
#include <vector>

#define APP_VERSION "3.0.0"          // shown in Settings; keep app.rc and app.manifest the same

#define WM_APP_TOAST (WM_APP + 1)   // lParam = Toast*  (receiver deletes)
#define WM_APP_STATUS (WM_APP + 2)  // status text changed; wParam = 1 when "last notification" found nothing
#define WM_APP_CLOSELIST (WM_APP + 3)
#define WM_APP_MEDIA (WM_APP + 4)   // lParam = Media*  (receiver deletes)

#define WM_APP_TRAY (WM_APP + 5)    // the tray icon or its notification was clicked

typedef std::wstring wstr;

struct Toast {
    wstr app, title, body, image;
    uint32_t accent;
    FILETIME time;
};

struct Media {  // what is playing right now, in any app
    bool active = false, playing = false, canToggle = false, canPrev = false, canNext = false, canSeek = false;
    int64_t pos = 0, length = 0;  // milliseconds; length 0 = unknown, such as a live stream
    ULONGLONG at = 0;             // GetTickCount64() when pos was true
    int64_t now() const { int64_t p = pos + (playing ? (int64_t)(GetTickCount64() - at) : 0); return p < 0 ? 0 : p > length ? length : p; }
    wstr title, artist;
    std::vector<uint8_t> cover;  // image file as delivered by the player app
};

// Loads a system DLL from System32 only, the first time it is needed.
FARPROC sysProc(const wchar_t* dll, const char* fn);
#define SYS(dll, fn) ((decltype(&fn))sysProc(L##dll, #fn))

wstr utf16(const char* s, int n = -1);
std::string utf8(const wstr& s);

// notify.cpp
void notifyStart(HWND target);
void notifyStop();
void notifyLatest();                 // ask for the newest stored notification
bool notifyStatus(wstr& text);       // returns true when at least one source works

// media.cpp
enum { MC_PREV, MC_TOGGLE, MC_NEXT, MC_COUNT };
void mediaStart(HWND target);
void mediaStop();
void mediaCommand(int c);            // MC_...
void mediaSeek(int64_t ms);

// audio.cpp
enum { BANDS = 40 };
void audioStart();
void audioStop();
void audioLevels(float* out);        // BANDS values 0..1, low to high tones; all 0 while stopped
