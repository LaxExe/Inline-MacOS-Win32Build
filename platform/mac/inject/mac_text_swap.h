#pragma once

#include "core/injection/injection_op.h"
#include <ApplicationServices/ApplicationServices.h>
#include <string>
#include <sys/types.h>

// Replaces the text in front of the caret in one step, through Accessibility, so there is nothing half finished for
// the user to see. Only for standard AppKit text boxes, which treat it exactly like typing: the app is notified and
// Undo works. Browsers, Electron and custom editors get key events instead.
//
// Hook thread only.
class MacTextSwap {
public:
    enum class Result {
        Done,
        NotPossible,      // nothing was changed: use key events
        Refused,          // the box disagrees about what precedes the caret, so any edit would damage the text
        SelectedForTyping // the old text is selected but still there: typing the new text will replace it
    };
    ~MacTextSwap();
    Result replace(pid_t pid, const InjectionOp& op);

private:
    bool isStandardTextBox(AXUIElementRef element);

    AXUIElementRef judged_ = nullptr; // the last element looked at, and what we found
    bool judgedOk_ = false;
    pid_t slowApp_ = 0; // took too long to answer; not asked again until another app has been used
};

// The parts that need no other process, tested on their own.
bool endsWithExpected(const std::wstring& found, const std::wstring& expected);
