# Portable Desktop

A small, clean full-screen clock for Windows with a timer, stopwatch, focus timer and alarm. It can also show your Windows notifications as cards and control the music that is playing. It is a native C++ app in a single exe of about 530 KB, with nothing to install.

Up to version 2 this app was called **Digital Clock**.

![Clock with a wallpaper and notification cards](docs/notifications.png)

## Features

- **Large clock** with optional seconds, date, and 12-hour or 24-hour format
- **Timer**: pick a time with the buttons or type it (`130` is 1:30)
- **Stopwatch** with laps
- **Focus timer**: work and break rounds with a longer break after every fourth round; you choose the lengths
- **Alarm**: once, every day, or on weekdays, with snooze
- **Your style**: any installed font, any color, adjustable size, and nine positions
- **Backgrounds**: dark, light, or your own image with dim and blur
- **Notification cards** in any corner, with adjustable duration and count
- **Media player** for whatever is playing (Spotify, a browser, most other players): cover, title, previous, play/pause, next and a time slider. It sits directly on the background, can be resized from 70 to 300 %, and can stay visible, hide by itself, or be turned off. It stays with the app that is playing, so a short video elsewhere does not replace your music. The same goes for a video in another tab of the same browser: the clock stays on the music while its tab still plays (in Firefox it sees which tab makes sound, in other browsers it goes by the window titles). The buttons are unavailable until the browser reports the music again
- **Audio visualizer** along the bottom of the window, as bars or a wave, with adjustable height
- **Album art background**: the cover of the current song fills the whole window, with its own dim and blur
- **Full screen**, with the top bar and mouse pointer hidden when idle
- **Keeps the screen awake** while it is running (optional)

Timer, stopwatch, focus timer and alarm keep running while you look at the clock or another tool, and they are kept when you close and reopen the app. They can only ring **while the app is open** (minimized is fine) and the PC is not asleep. While one of them is running or set, the app keeps the PC from going to sleep by itself; the screen may still turn off.

## Screenshots

**Timer**

![Timer](docs/timer.png)

| Dark | Light |
| --- | --- |
| ![Dark theme](docs/dark.png) | ![Light theme](docs/light.png) |

**Settings panel**

![Settings panel](docs/settings.png)

The names and messages in these screenshots are made-up samples.

## Download and run

1. Download `Portable.Desktop.exe` from this repository's **Releases** page.
2. Put it in any folder and double-click it.

Coming from Digital Clock 2? Your settings and wallpaper are taken over the first time you start Portable Desktop.

The app requires 64-bit Windows 10 or 11. The exe is not code-signed, so Windows SmartScreen may show a warning the first time you open it.

## Controls

| Action | How |
| --- | --- |
| Enter or leave full screen | `F11`, or the first button in the top bar |
| Leave full screen or close settings | `Esc` |
| Switch between light and dark | Sun or moon button |
| Open settings | Gear button |
| Minimize, maximize or restore, close | Buttons at the top right |
| Dismiss a notification card | Click it |
| Switch between clock, timer, stopwatch, focus and alarm | Tabs in the top bar |
| Start or pause the open tool | `Space` or `Enter` |
| Stop the ringing | `Space`, `Enter` or `Esc`, or the button |
| Type a time for the timer or alarm | Number keys and `Backspace` |
| Add a lap, reset | `L`, `R` |
| Previous, play or pause, next | Buttons on the player, or `←`, `Space` (while the clock is shown), `→` |
| Jump to another moment in the song | Click or drag the time slider, if the player app allows it |
| Use the song cover as the background | Picture button on the player, or **Album Art** in settings |

If the top bar is hidden, move the mouse to bring it back.

## Privacy

- The app has no networking code. It does not send anything anywhere.
- To show notification cards, it reads the Windows notification database and notification popups on your own PC. Turn off **Show Windows Notifications** in settings to stop this.
- To show the media player, it asks Windows what is playing. Turn off **Show Player** and the visualizer, and use a background other than **Album Art**, to stop this.
- The visualizer listens to the sound this PC plays (not the microphone) while a song or video is playing. Nothing is recorded or stored. Set **Audio Visualizer** to **Off** to stop this.
- Settings and a copy of your chosen wallpaper are stored in `%APPDATA%\PortableDesktop`. The older `%APPDATA%\DigitalClock` folder is only read once, to take over your settings, and is left as it is.
- If the app crashes, it writes a technical `crash.txt` next to the exe.

## Build from source

You need either MinGW-w64 (`g++` and `windres` in `PATH`) or the Visual Studio Build Tools with the C++ workload. Close the app, then run:

```bat
source\build.cmd
```

This creates `Portable Desktop.exe` in the main folder.

| File | Purpose |
| --- | --- |
| `source/main.cpp` | Window, settings, clock, and notification cards |
| `source/tools.cpp` | Timer, stopwatch, focus timer, and alarm |
| `source/draw.cpp` | Software renderer for shapes, text, blur, and images |
| `source/notify.cpp` | Reads Windows notifications on a background thread |
| `source/media.cpp` | Shows and controls the current song on a background thread |
| `source/audio.cpp` | Turns the sound being played into visualizer levels |
