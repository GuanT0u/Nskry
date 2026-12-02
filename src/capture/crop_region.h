#pragma once

namespace nskry {

/// Axis-aligned rectangle describing the sub-region to crop from a captured frame.
/// Coordinates are relative to the top-left of the captured window content.
struct CropRegion {
    int x      = 0;
    int y      = 0;
    int width  = 0;
    int height = 0;
};

} // namespace nskry
