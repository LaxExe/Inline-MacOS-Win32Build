#include "platform/win/inject/win_injector.h"
#include <algorithm>

static INPUT keyInput(WORD vk, WORD scan, DWORD flags) {
    INPUT in = {};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = scan;
    in.ki.dwFlags = flags;
    in.ki.dwExtraInfo = kInlineInputTag;
    return in;
}

std::vector<INPUT> buildInputBatch(const InjectionOp& op, HeldShift shift, const TriggerKey& trigger) {
    std::vector<INPUT> batch;
    std::wstring text = (op.type == InjectionOp::BACKSPACE_N || op.type == InjectionOp::MOVE_CARET) ? L"" : op.text;
    const int backspaces = (op.type == InjectionOp::BACKSPACE_N || op.type == InjectionOp::REPLACE_TEXT) ? op.count : 0;
    const bool replay = op.endsWithTriggerKey && trigger.vk != 0 && !text.empty();
    if (replay) text.pop_back();
    batch.reserve(static_cast<size_t>(backspaces) * 2 + text.size() * 2 + 5);

    // Typing "?" or ":" finishes a word with Shift still down, and Shift+Backspace is not Backspace everywhere.
    if (shift.left) batch.push_back(keyInput(VK_LSHIFT, 0x2A, KEYEVENTF_KEYUP));
    if (shift.right) batch.push_back(keyInput(VK_RSHIFT, 0x36, KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY));

    // Windows merges repeated presses of one key into a single message with a count, which many apps ignore. So a key
    // is released before it is pressed again. Every other release waits until the finished word is on its way: the app
    // redraws whenever it catches up, and each event before that point is a chance to see the word half fixed.
    std::vector<INPUT> releases;
    for (int i = 0; i < backspaces; ++i) {
        batch.push_back(keyInput(VK_BACK, 0x0E, 0));
        batch.push_back(keyInput(VK_BACK, 0x0E, KEYEVENTF_KEYUP));
    }
    for (wchar_t c : text) {
        const WORD unit = static_cast<WORD>(c);
        const auto held = std::find_if(releases.begin(), releases.end(), [&](const INPUT& in) { return in.ki.wScan == unit; });
        if (held != releases.end()) {
            batch.push_back(*held);
            releases.erase(held);
        }
        batch.push_back(keyInput(0, unit, KEYEVENTF_UNICODE));
        releases.push_back(keyInput(0, unit, KEYEVENTF_UNICODE | KEYEVENTF_KEYUP));
    }

    if (shift.left) batch.push_back(keyInput(VK_LSHIFT, 0x2A, 0));
    if (shift.right) batch.push_back(keyInput(VK_RSHIFT, 0x36, KEYEVENTF_EXTENDEDKEY));

    // Key-down only: the user is still holding this key, and their own release completes it.
    if (replay) batch.push_back(keyInput(trigger.vk, trigger.scan, trigger.extended ? KEYEVENTF_EXTENDEDKEY : 0));

    batch.insert(batch.end(), releases.begin(), releases.end());
    return batch;
}

static bool isDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool WinInjector::executeImmediate(const InjectionOp& op) {
    // With one of these held, our backspaces would become commands such as "delete previous word".
    if (isDown(VK_CONTROL) || isDown(VK_MENU) || isDown(VK_LWIN) || isDown(VK_RWIN)) return false;

    const bool replay = op.endsWithTriggerKey && trigger_.vk != 0 && !op.text.empty();
    std::vector<INPUT> batch;
    auto swapped = WinTextSwap::Result::NotPossible;
    if (settled_ && !op.before.empty() && op.type != InjectionOp::TYPE_TEXT) {
        std::wstring text = op.type == InjectionOp::BACKSPACE_N ? L"" : op.text;
        if (replay) text.pop_back(); // the real key follows on its own
        swapped = swap_.replace(op.before, op.count, text);
    }
    if (swapped == WinTextSwap::Result::Refused) return false;
    if (swapped == WinTextSwap::Result::Done) {
        if (replay) batch.push_back(keyInput(trigger_.vk, trigger_.scan, trigger_.extended ? KEYEVENTF_EXTENDEDKEY : 0));
    } else {
        keyEditUs_ = nowUs();
        InjectionOp keys = op;
        if (swapped == WinTextSwap::Result::SelectedForTyping) keys.count = 1; // one Backspace clears the selection
        batch = buildInputBatch(keys, {isDown(VK_LSHIFT), isDown(VK_RSHIFT)}, trigger_);
    }
    if (batch.empty()) return true;

    const UINT total = static_cast<UINT>(batch.size());
    UINT sent = SendInput(total, batch.data(), sizeof(INPUT));
    if (sent == 0) return false;
    for (int retry = 0; sent < total && retry < 3; ++retry) { // never leave half an edit behind
        sent += SendInput(total - sent, batch.data() + sent, sizeof(INPUT));
    }
    triggerReplayed_ = op.endsWithTriggerKey;
    return true;
}
