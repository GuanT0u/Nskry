#pragma once
#include <windows.h>
#include <cstdint>

namespace studio {
inline bool SafeSize(int w, int h) {
    return w > 0 && h > 0 && w <= 32767 && h <= 32767 && int64_t(w) * h <= 64000000;
}
struct Handle {
    HANDLE value;
    ~Handle() {
        if (value)
            CloseHandle(value);
    }
};
struct View {
    void *data;
    ~View() {
        if (data)
            UnmapViewOfFile(data);
    }
};
inline BITMAPINFO Format(int w, int h) {
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    return info;
}
} // namespace studio
