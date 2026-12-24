#pragma once

#include <string>

struct InjectionOp {
    enum Type { BACKSPACE_N, TYPE_TEXT, REPLACE_TEXT, MOVE_CARET } type = TYPE_TEXT;
    int count = 0;
    std::wstring text;
    int generation_token = 0;
    enum Source { TIER1, TIER2, GHOST_ACCEPT, UNDO_CORRECTION } source = TIER1;
    // The last character of `text` is the key the user is pressing right now. Platforms that can replay the
    // original key should do so instead of synthesising a character, so apps see a genuine key press.
    bool endsWithTriggerKey = false;
    // What must be in front of the caret for this edit to be right, at least `count` characters. Empty if not certain.
    // An injector may replace text directly instead of pressing keys only after checking that the app agrees.
    std::wstring before;
};
