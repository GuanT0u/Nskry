#pragma once
#include "ui/ui_preferences.h"
#include "nskry_toolbar_hint.h"

namespace nskry {
class ToolbarTooltip : public ToolbarHint {
public:
    ToolbarTooltip() : ToolbarHint(GetDesktopPalette) {}
};
} // namespace nskry
