#pragma once

#include "image_translation.h"

namespace nskry::translate {

class InPlaceOverlay {
public:
    bool Show(HINSTANCE module, RECT screenRegion, HWND returnFocus, TranslationBitmap image);
    bool ShowAdjacent(HINSTANCE module, RECT screenRegion, HWND returnFocus, TranslationBitmap image, UINT dpi);
    void Close();
    void Unregister(HINSTANCE module);

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wp, LPARAM lp);
    static void CALLBACK ForegroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    void Paint(HDC dc) const;
    bool ShowViewport(HINSTANCE module, RECT viewport, HWND returnFocus, TranslationBitmap image, SIZE size);

    static InPlaceOverlay *s_passive;
    HWND m_window{}, m_returnFocus{}, m_foreground{};
    HWINEVENTHOOK m_foregroundHook{};
    TranslationBitmap m_image;
    SIZE m_imageSize{};
    POINT m_imageOffset{};
    UINT m_dpi{96};
};

} // namespace nskry::translate
