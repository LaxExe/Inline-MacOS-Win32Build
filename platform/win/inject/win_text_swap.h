#pragma once

#include "platform/win/win_common.h"
#include <string>

// Replaces the text in front of the caret in one step in Windows' own text boxes (EDIT and RichEdit, which includes
// Notepad), so there is nothing half finished for the user to see. The box treats it as typing: its owner is notified
// and Undo works. Everything else gets key events.
//
// Hook thread only.
class WinTextSwap {
public:
    enum class Result {
        Done,
        NotPossible,      // nothing was changed: use key events
        Refused,          // something is selected, such as an address bar's own completion: an edit would damage the text
        SelectedForTyping // the old text is selected but still there: typing the new text will replace it
    };
    // Deletes `count` characters and inserts `text`, provided `before` is exactly what precedes the caret.
    Result replace(const std::wstring& before, int count, const std::wstring& text);

private:
    void avoidForNow(HWND box) { slow_ = box; slowUntil_ = GetTickCount64() + 3000; }
    HWND slow_ = nullptr; // took too long to answer
    ULONGLONG slowUntil_ = 0;
};

bool isNativeTextBoxClass(const std::wstring& windowClass);
