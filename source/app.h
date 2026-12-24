// Digital Clock - shared declarations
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

#define WM_APP_TOAST (WM_APP + 1)   // lParam = Toast*  (receiver deletes)
#define WM_APP_STATUS (WM_APP + 2)  // status text changed; wParam = 1 when "last notification" found nothing
#define WM_APP_CLOSELIST (WM_APP + 3)

typedef std::wstring wstr;

struct Toast {
    wstr app, title, body, image;
    uint32_t accent;
    FILETIME time;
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
