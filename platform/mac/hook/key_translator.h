#pragma once

#include "core/engine/key_event.h"
#include "core/interfaces/IKeyboardHook.h"
#include <string>

// Turns raw key codes into the text they type under the user's current keyboard layout.
// Input sources may only be queried on the main thread, so the layout is cached there and read from the tap thread.

void startKeyboardLayoutTracking();                       // main thread; follows later layout switches by itself
bool useKeyboardLayoutForTest(const std::string& sourceId); // e.g. "com.apple.keylayout.French"
KeyEvent translateMacKey(const RawKeyEvent& raw);
