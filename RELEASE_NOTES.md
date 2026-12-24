Corrections now happen in one step instead of looking like someone pressing Backspace, and the Mac app runs on far more Macs.

### Better
- **No more visible backspacing in ordinary apps.** In standard text boxes, such as TextEdit, Notes-style editors and Notepad, Inline swaps the whole word at once. In our tests on both systems a half-fixed word was never shown, where 1.14 showed one in about every second fix on the Mac. Browsers and apps like Slack still need key presses; there it is quicker on the Mac and unchanged on Windows.
- **The Mac app runs on Intel and Apple Silicon, from macOS 12.** Earlier versions only opened on macOS 26 with Apple Silicon. Tested on macOS 15 and 26, and on an Intel Mac.
- **Smarter spelling.** It understands how people really misspell words: `artical`, `leasure`, `comand`, `belive`. On a list of common mistakes kept aside for testing, wrong guesses fell by half.
- **Check for Updates** in the menu opens the download page. Inline itself still never goes online.

### Fixed
- Inline never suggests a crude or sexual word, and never "corrects" anything into one. If you type one yourself it is left alone.
- Text that arrives all at once from dictation or a text expander is no longer mixed up.
- Address bars that complete what you type are left alone while they do it.
- Mac: the first word in Chrome and similar apps is corrected even if the app was still starting.
- Mac: a long text shortcut could lose an emoji.

### Install
- **Mac (macOS 12 or later, Apple Silicon or Intel):** open `Inline-v1.15-macOS.dmg` and drag Inline to Applications, or run `brew install LaxExe/tap/inline`
- **Windows 10 (2004) or 11, 64-bit:** run `Inline-v1.15.0-Windows-Setup.exe`. No administrator password needed.

These installers are not code-signed yet, so Windows SmartScreen and macOS Gatekeeper show a warning. After updating on a Mac, you may need to allow Accessibility and Input Monitoring again.

### Good to know
- If macOS's own autocorrect is on, it can change words Inline left alone. Inline's menu links to the setting.
- Apps running as administrator, and Chinese, Japanese and Korean input, are not corrected.
- Ghost text is still in beta and off by default.
