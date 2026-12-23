# Inline for Windows

System-wide autocorrect with single-key undo, plus optional ghost text. Same engine and interface as the Mac app.
Needs 64-bit Windows 10 version 2004 or later.

## Install

Run `Inline-v1.14.0-Windows-Setup.exe`. It installs for your user only and needs no administrator password.
The installer is not code-signed yet, so Windows SmartScreen shows a warning the first time.

| Action | Shortcut |
| :--- | :--- |
| Undo a correction | `Backspace` right after it |
| Add highlighted word to known words | `Ctrl+Alt+Shift+D` (changeable in Settings) |
| Pause or resume autocorrect | `Ctrl+Alt+Shift+K` |
| Turn ghost text on or off | `Ctrl+Alt+Shift+G` |
| Accept ghost text | `Tab` |

## Uninstall

Settings > General > Uninstall, or Windows Settings > Apps > Installed apps. Your words and settings are kept unless
you choose to delete them. For scripts: `Inline.exe --uninstall [--delete-data]`.

## How it fits together

```
gui/                 Qt interface, shared by both platforms
core/engine/         TypingEngine: all typing behaviour, no UI or OS code
core/                dictionary, corrector, undo, sentence tracking, prediction
platform/win/        hook, SendInput, field detection, caret, overlay, model client
platform/mac/        the Mac equivalents
```

Rules worth knowing before changing anything:

- **Never edit a word that was not seen in full.** After a click, arrow key, paste, pause or app switch the engine
  asks the app what is before the caret. Until it knows, it leaves that word alone.
- **Never act on an unidentified field.** A field is `Unknown` until UI Automation confirms it is not a password box.
- **Each edit is one `SendInput` call** tagged with `kInlineInputTag`, ending with the user's own key replayed.
- **The hook callback must stay fast.** Windows silently removes slow hooks. No disk, no cross-process calls, no UI.
- **Injection happens on the hook thread only.** From any other thread it can deadlock against the hook.

## Build and test

On Windows, in a Developer PowerShell with Qt 6.8 or later on `CMAKE_PREFIX_PATH`:

```powershell
bash tools/fetch_model.sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -j 4
./tools/package_win.ps1
```

`WindowsEndToEnd` types into real windows: do not touch the keyboard while it runs.

On a Mac, everything except the Qt app can be cross-compiled as a check:

```bash
cmake -B build_mingw -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/mingw-w64.cmake -DINLINE_BUILD_GUI=OFF && cmake --build build_mingw
```

| Stage | Check |
| :--- | :--- |
| Correction quality | `Tier1Test`, and `GoldenParity` (30,000 results identical to the Mac engine) |
| Typing behaviour | `TypingEngine.*`, including a fuzzer that types, clicks, pastes and undoes at random |
| Windows building blocks | `WinPlatformUnits` |
| Real hook, real windows | `WindowsEndToEnd`, including Edge and Notepad |
| Mac app | `ctest` on a Mac, plus `live_typing` (CI only: it takes over the keyboard) |
| Installed product | `tools/smoke_test_win.ps1` installs, types, checks idle CPU and uninstalls |

## Known limits

- Apps running as administrator ignore Inline; Windows blocks input from normal apps.
- Password boxes drawn by apps that expose nothing to accessibility tools cannot be recognised. Exclude such apps in Settings.
- Chinese, Japanese and Korean input methods are left alone.
- Remote desktop and virtual machine windows are excluded by default.
- In apps that expose no text to accessibility tools, the first word after moving the caret is not corrected.
