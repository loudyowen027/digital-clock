# Digital Clock

A small, clean full-screen clock for Windows that can also show your Windows notifications as cards on top of it. It is a native C++ app in a single exe of about 350 KB, with nothing to install.

![Clock with a wallpaper and notification cards](docs/notifications.png)

## Features

- **Large clock** with optional seconds, date, and 12-hour or 24-hour format
- **Your style**: any installed font, any color, adjustable size, and nine positions
- **Backgrounds**: dark, light, or your own image with dim and blur
- **Notification cards** in any corner, with adjustable duration and count
- **Full screen**, with the top bar and mouse pointer hidden when idle
- **Keeps the screen awake** while it is running (optional)

## Screenshots

| Dark | Light |
| --- | --- |
| ![Dark theme](docs/dark.png) | ![Light theme](docs/light.png) |

**Settings panel**

![Settings panel](docs/settings.png)

The names and messages in these screenshots are made-up samples.

## Download and run

1. Download `Digital.Clock.exe` from this repository's **Releases** page.
2. Put it in any folder and double-click it.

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

If the top bar is hidden, move the mouse to bring it back.

## Privacy

- The app has no networking code. It does not send anything anywhere.
- To show notification cards, it reads the Windows notification database and notification popups on your own PC. Turn off **Show Windows Notifications** in settings to stop this.
- Settings and a copy of your chosen wallpaper are stored in `%APPDATA%\DigitalClock`.
- If the app crashes, it writes a technical `crash.txt` next to the exe.

## Build from source

You need either MinGW-w64 (`g++` and `windres` in `PATH`) or the Visual Studio Build Tools with the C++ workload. Close the app, then run:

```bat
source\build.cmd
```

This creates `Digital Clock.exe` in the main folder.

| File | Purpose |
| --- | --- |
| `source/main.cpp` | Window, settings, clock, and notification cards |
| `source/draw.cpp` | Software renderer for shapes, text, blur, and images |
| `source/notify.cpp` | Reads Windows notifications on a background thread |
