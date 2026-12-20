#pragma once

#include <windows.h>
#include <string_view>
#include "ui/ui_preferences.h"

namespace nskry {

// Draws a pixel-accurate inspection loupe next to an active crop/resize
// pointer. sourceBounds and sourcePoint use the coordinate system of source.
void DrawPrecisionLoupe(HDC target, HDC source, RECT sourceBounds, POINT sourcePoint,
                        POINT cursorPoint, RECT targetBounds,
                        std::wstring_view coordinateText, const DesktopPalette& palette, UINT dpi);

} // namespace nskry
