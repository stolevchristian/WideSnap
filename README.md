# WideSnap

A tiny Windows app that snaps windows into vertical columns. I made it for my ultrawide monitor, where "left half / right half" is useless and what you actually want is three or four side-by-side columns.

<!-- TODO: add a gif -->

## Why I made this

I used PowerToys FancyZones for a long time. It works, but every time I wanted a slightly different layout I had to open the editor, fiddle with it, save, and go back. And installing all of PowerToys just for one feature always felt like a lot.

So I built (with a lot of help from Claude) a small replacement that does the one thing I need, and lets me change the layout *while I'm dragging a window*.

## What's different from FancyZones

- **You edit the layout on the fly.** While dragging a window, scroll the mouse wheel to make the zone under the cursor wider or narrower (2% of the screen per notch). Ctrl+scroll splits a zone in two or removes it. There's no editor window and no separate layout screen.
- **Snapped windows follow along.** If you resize, split, or remove zones, the windows already sitting in those zones move and resize live while you do it.
- **Span two zones by dropping near the edge.** Hold the cursor within about 40px of the line between two zones and both get highlighted. Drop there and the window covers both. No extra key needed.
- **Each monitor has its own layout**, and it's remembered between runs. It's saved to `%APPDATA%\WideSnap\layouts.txt`, a plain text file with one line per monitor.
- **It's just one small exe.** No PowerToys, no .NET, no installer, no background services besides itself. It's built with the static C++ runtime, so you don't need the VC++ redistributable either.
- **It can snap admin windows.** Windows doesn't let a normal app move windows that belong to a program running as administrator (this is called UIPI). So if WideSnap runs normally, elevated windows like Task Manager or an admin terminal just won't snap. If you use `--install` (see below), it starts as admin at logon and can snap those too. (PowerToys has a run-as-admin option as well, to be fair.)
- **No weird gaps.** Windows 10/11 windows have invisible resize borders around them. WideSnap snaps the *visible* frame to the zone, so windows line up edge to edge.

### What it doesn't do

Being honest about it:

- **Columns only.** No rows, no grids, no free-form custom layouts. Up to 8 columns per monitor, each at least 5% of the screen wide.
- **No settings UI.** The only menu is the tray icon (reset layouts, exit).
- **No hotkeys** for moving windows between zones. It's all mouse.
- It only snaps normal resizable windows (fixed-size dialogs and tool windows are ignored).
- **Windows 10/11 only.**

## How to use it

Start dragging a window by its title bar, then hold **Shift**. The zones show up on the monitor under your cursor, with the width of each zone shown in the middle.

| Do this (while dragging) | What happens |
| --- | --- |
| Hold **Shift** | Show the zones |
| Drop with **Shift** still held | Snap into the highlighted zone |
| Let go of Shift, then drop | Drop normally, no snapping |
| Cursor near the line between two zones | Target both zones (span) |
| **Shift + scroll** up / down | Grow / shrink the highlighted zone (or both, when spanning) |
| **Shift + Ctrl + scroll up** | Split the highlighted zone in two |
| **Shift + Ctrl + scroll down** | Remove the highlighted zone |
| **Shift + middle click** | Reset this monitor to 3 equal zones |

A few more details:

- Ctrl+scroll only works when a single zone is highlighted, not when you're spanning two.
- When Shift isn't held, the scroll wheel and middle click behave completely normally.
- If you press **Esc** during a drag, or just click the title bar without moving, a snapped window stays in its zone.
- If you resize a snapped window by hand (dragging its border), WideSnap stops managing it.
- Dragging a snapped window out without Shift un-snaps it.
- New monitors start with 3 equal columns.

There's a tray icon (right or left click it) with two options: **Reset all layouts** and **Exit**.

## Install

1. Download `WideSnap.exe` from the [latest release](https://github.com/stolevchristian/WideSnap/releases/latest).
2. Run it. It sits in the system tray, and that's it.

The exe isn't signed, so Windows SmartScreen might warn you the first time. Click "More info" and then "Run anyway".

### Start with Windows

Put the exe somewhere permanent (like `C:\Tools\WideSnap.exe`) and run:

```
WideSnap.exe --install
```

You'll get a UAC prompt. This creates a scheduled task called "WideSnap" that runs it as administrator every time you log on (so it can snap admin windows, see above). It also restarts WideSnap right away through that task.

To remove it again:

```
WideSnap.exe --uninstall
```

That deletes the task and stops the running instance. The task points at the exe's exact path, so if you move the exe, run `--install` again from the new spot.

## How it works

For the curious, the whole thing is around 1,300 lines of plain Win32 C++.

- A `SetWinEventHook` for `EVENT_SYSTEM_MOVESIZESTART` / `EVENT_SYSTEM_MOVESIZEEND` tells it when any window starts and stops being dragged.
- Only during a drag, it installs a low-level mouse hook to grab the scroll wheel and middle click. If Shift isn't held, those events pass straight through. The hook is removed as soon as the drag ends.
- A 16ms timer follows the cursor during the drag to figure out which zone(s) you're pointing at.
- A layout is just a list of column widths as fractions that add up to 1. When a zone grows, it takes the space from the other zones in proportion to how much room they have left above the 5% minimum. When it shrinks, the space goes back to the others in proportion to their width.
- The overlay is a click-through, topmost layered window. It's drawn into a 32-bit bitmap and shown with `UpdateLayeredWindow`.
- When snapping, it reads `DWMWA_EXTENDED_FRAME_BOUNDS` to find the visible frame and offsets the window by the invisible borders.
- It's per-monitor DPI aware (v2), and a named mutex keeps only one copy running.

The code:

- `main.cpp` - startup, command line (`--install` / `--uninstall`), single-instance check, tray icon and menu.
- `Snapper.cpp/.h` - the main logic: watching drags, the mouse hook, picking the target zone, snapping, and keeping snapped windows in place when the layout changes.
- `Layout.cpp/.h` - the column math (grow, shrink, split, remove) and loading/saving `layouts.txt`.
- `Overlay.cpp/.h` - draws the zones on screen while you drag.
- `Install.cpp/.h` - creates/removes the scheduled task for starting at logon.

## Building from source

You need Visual Studio 2022 or 2026 with the **Desktop development with C++** workload. The project prefers the VS 2026 toolset (v145) but automatically falls back to whatever your Visual Studio has (e.g. v143 on VS 2022), so you don't need to change anything.

Open `WideSnap.slnx` (or `WideSnap/WideSnap.vcxproj`), pick **Release | x64**, and build.

Releases are built automatically by GitHub Actions whenever a `v*` tag is pushed.

## Credits

Made by [stolevchristian](https://github.com/stolevchristian), with help from Claude.

MIT licensed, see [LICENSE](LICENSE).
