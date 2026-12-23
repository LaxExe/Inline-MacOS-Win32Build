#pragma once

#include "core/interfaces/ICaretTracker.h"

// Finds where the text caret is on screen, for drawing ghost text beside it. Called only from the ghost worker.
//
// Geometry is returned in DIPs (physical pixels / monitor scale), the unit the shared layout code was tuned in,
// with the scale attached so the overlay can convert back exactly.
class WinCaretTracker final : public ICaretTracker {
public:
    std::optional<CaretRect> getCaretScreenRect() override;
    std::optional<CaretGeometry> getCaretGeometry() override;
};

struct TextColors { uint32_t text; uint32_t background; };
// Colour for ghost text given what the app reported (0 = unknown) and whether the app looks dark.
uint32_t ghostTextColor(uint32_t reported, bool darkSurface);
