#pragma once

#include <string>

// Words Inline must never put in someone's text on its own: not as a suggestion, and not as a "correction" of something
// else. The dictionaries come from web text and rank these far too high. Typing them is the user's business, so they are
// still valid words and are left exactly as typed.
bool isCrudeWord(const std::wstring& lowercaseWord);
// Any word of a phrase, ignoring case and punctuation.
bool containsCrudeWord(const std::wstring& phrase);
