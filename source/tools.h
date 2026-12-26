// Timer, stopwatch, focus timer and alarm: what they count, say and offer. main.cpp places and draws them.
#pragma once
#include "app.h"

enum { V_CLOCK, V_TIMER, V_STOPWATCH, V_FOCUS, V_ALARM, V_COUNT };
enum { A_MAIN, A_STOP, A_RESET, A_PLUS, A_MINUS, A_LAP, A_SKIP, A_PRESET, A_SHIFT, A_REPEAT, A_SNOOZE };  // what a button does
enum { BL_PLAIN, BL_MAIN, BL_ON, BL_STOP, BL_DISABLED };                                                    // how it looks
struct ToolBtn { int act, arg; const wchar_t* text; int look, row; };

extern int g_ringing;                                   // the tool that is ringing, or 0
void toolText(int view, bool h24, wstr& big, wstr& sub);
wstr toolBrief(bool h24);                               // one line about everything that is on, shown under the clock
bool toolOn(int view);                                  // running, or the alarm is set
bool toolCounting();                                    // the PC has to stay awake for it
void toolButtons(int view, std::vector<ToolBtn>& out);
void toolAct(int view, int act, int arg);               // also ends the ringing
bool toolKey(int view, WPARAM key);                     // digits, Backspace, Enter, Space, L, R; true when used
void toolLeave();                                       // forget half typed numbers
const std::vector<int64_t>& toolLaps();                 // total time at each lap
wstr toolHundredths(int64_t ms);
UINT toolNext(int view);                                // milliseconds until the visible text changes, 0 = not by itself
UINT toolWait();                                        // milliseconds until something has to be checked, 0 = nothing is on
int toolDue();                                          // the tool that ended just now, 0 = none, -1 = an alarm that was missed
void toolClockChanged();                                // the PC's time or time zone was changed
void toolLengths(int focus, int rest, int longRest);    // minutes
void toolSound(bool on, int volume, bool loop = true);  // volume in percent
void toolsSave(std::string& out);
void toolsLoad(const std::string& key, const std::string& value);
