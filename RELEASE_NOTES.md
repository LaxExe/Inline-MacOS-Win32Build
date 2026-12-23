System-wide autocorrect that runs entirely on your computer. Mac and Windows now share one engine and get the same features.

### New
- **Text shortcuts.** Type `omw` and get "on my way". Set up your own in Settings.
- **Recent corrections.** Open the menu and click one to stop Inline correcting that word.
- **Learns from you.** Undo the same correction twice and Inline remembers.
- **Pause** for an hour, until tomorrow, or only in the app you are using.
- **New setup guide** that takes under a minute and shows exactly which switch to turn on.
- **Uninstall or delete your data** from Settings. Your words are kept unless you say otherwise.
- Count of typos fixed, settings export and import, and a settings search that finds things by what they do.

### Fixed
- Finishing a word after clicking or backspacing into it no longer changes the part you did not type.
- About 900 names, brands and modern words such as `selfie`, `usa` and `anjali` are left alone.
- Mac: non-US keyboard layouts, the number pad, accents and input methods are read correctly.
- Mac: Settings no longer opens every time you log in.
- The dictionary loads faster and uses about half the memory.

### Install
- **Mac (Apple Silicon, macOS 26 or later):** open `Inline-v1.14-macOS.dmg` and drag Inline to Applications, or run
  `curl -fsSL https://raw.githubusercontent.com/LaxExe/Inline-MacOS-Win32Build/mac-branch/install.sh | bash`
- **Windows 10 (2004) or 11, 64-bit:** run `Inline-v1.14.0-Windows-Setup.exe`. No administrator password needed.

These installers are not code-signed yet, so Windows SmartScreen and macOS Gatekeeper show a warning. After updating on a Mac, you may need to allow Accessibility and Input Monitoring again.

### Good to know
- Intel Macs and versions before macOS 26 are not supported by this build. That was already true of 1.13.
- If macOS's own autocorrect is on, it can change words Inline left alone. Inline's menu links to the setting.
- Apps running as administrator, and Chinese, Japanese and Korean input, are not corrected.
- Ghost text is still in beta and off by default.
