#pragma once

#include "platform/win/win_common.h"
#include <string>
#include <uiautomation.h>

// Thin helpers over UI Automation. Every function must run on a thread initialised as MTA, never on the UI or
// hook thread: these are cross-process calls into whatever app has focus.

struct UiaSession {
    ComPtr<IUIAutomation> automation;
    ComPtr<IUIAutomationCacheRequest> focusCache;

    bool open(DWORD timeoutMs); // timeouts stop a hung app from hanging us
    ComPtr<IUIAutomationElement> focusedElement();
};

struct TextBeforeCaret {
    bool known = false;
    bool truncated = false;
    std::wstring text;
};

// The degenerate range at the caret (or the start of the selection). hasSelection is set if text is selected.
ComPtr<IUIAutomationTextRange> caretRange(IUIAutomationElement* element, ComPtr<IUIAutomationTextPattern>& pattern,
                                          bool& hasSelection);
TextBeforeCaret textBeforeCaret(IUIAutomationElement* element, int maxChars);
std::wstring rangeText(IUIAutomationTextRange* range, int maxChars);
std::wstring runtimeIdOf(IUIAutomationElement* element);
