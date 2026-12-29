# Captura

English | [Español](README.es.md)

**Captura** is an open-source screen capture tool for Windows. It lets you quickly capture an area of the screen, annotate it, and paste it into other applications or save it as a PNG. It is written in C++20 using Win32, Direct2D, DirectComposition, and GDI+.

Use it to share part of your screen, save frames from a video, document bugs, or mark details in the editor. The source is available so you can customize the selector, editor, and shortcuts to your liking.

## Why I made it

When I tried to take several screenshots in a row from the same browser tab, I ran into a problem with the native Windows capture tool. I could take one screenshot, but if I tried to take another a few seconds later, the tool would not activate or respond. To make it work again, I had to switch tabs and then return to the previous one.

This happened to me while taking screenshots of different moments in a YouTube video. That is why I made my own capture tool and gradually improved it with an editor, support for multiple monitors, and performance optimizations. I am not a programmer. I made it with the help of AI.

Captura is designed to make consecutive captures easier. I have not determined what caused the Windows issue, but I experienced it on several computers.

## Features

- Rectangular, freeform, window, single-monitor, and full-desktop captures.
- Editor with a smoothed pen, highlighter, arrows, rectangles, circles, and undo.
- Clipboard copying and PNG saving to `Pictures\Capturas`.
- With file saving enabled, you can paste the PNG as a file on the desktop using `Ctrl + V`.
- A system tray icon to open the capture folder, toggle saving, and quit.

## Build

Requirements are Windows 11 x64, Visual Studio or Visual Studio Build Tools with **Desktop development with C++**, and a recent Windows SDK.

1. Clone or download the repository.
2. Run `build.cmd` from the project directory.
3. Open `build\captura.exe`.

The script locates the Visual Studio tools using `vswhere`. The executable is built locally and does not require administrator privileges.

## Shortcuts

While Captura is running, `Win + Shift + S` opens its selector. A keyboard hook intercepts that combination in the current session. If the hook cannot be installed, the app tries `Ctrl + Shift + F12` as a fallback. When Captura exits, Windows handles its shortcut again. Some elevated applications may prevent interception.

To start Captura automatically with Windows, run `startup.ps1 -Action Install` from PowerShell. To remove the shortcut, use `startup.ps1 -Action Remove`. Captura does not add itself to startup automatically.

## Development

The main source is in `src/captura.cpp`. `app.manifest` sets the execution level. The selector takes a copy of the screen when a capture is activated. Images are saved locally according to the system tray setting.

You can modify and redistribute the code under the MIT license. See [LICENSE](LICENSE).
