#include "qr_scan.h"
#include <quirc.h>
#include <winhttp.h>
#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

namespace nskry::qr {
std::wstring WebUrl(std::string_view bytes) {
    if (bytes.empty() || bytes.size() > QUIRC_MAX_PAYLOAD) return {};
    std::wstring url(bytes.size(), L'\0');
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                            int(bytes.size()), url.data(), int(url.size()));
    if (!length) return {};
    url.resize(length);
    for (wchar_t ch : url) {
        if (ch <= 32 || (ch >= 127 && ch <= 159) || ch == L'"' || ch == L'\\' ||
            ch == L'<' || ch == L'>' || (ch >= 0x2028 && ch <= 0x202e) ||
            (ch >= 0x2066 && ch <= 0x2069)) return {};
    }
    const auto split = url.find(L"://");
    if (split != 4 && split != 5) return {};
    auto authority = std::wstring_view(url).substr(split + 3);
    authority = authority.substr(0, authority.find_first_of(L"/?#"));
    if (authority.empty() || authority.front() == L':' || authority.back() == L':' ||
        authority.find_first_of(L"@%") != authority.npos) return {};

    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = DWORD(-1);
    if (!WinHttpCrackUrl(url.c_str(), DWORD(length), 0, &parts) ||
        (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) ||
        !parts.dwHostNameLength || !parts.nPort) return {};
    return url;
}

namespace {
// Read bounded strips so a large selection never requires a second full BGRA bitmap.
bool ReadGray(HBITMAP bitmap, int width, int height, int step, int scale, int stride,
              std::vector<uint8_t>& gray) {
    constexpr int rows = 32;
    std::vector<RGBQUAD> pixels(size_t(width) * rows);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    const auto dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    bool ok = true;
    for (int y = 0; y < height; y += rows) {
        const int count = std::min(rows, height - y);
        if (GetDIBits(dc, bitmap, y, count, pixels.data(), &info, DIB_RGB_COLORS) != count) {
            ok = false;
            break;
        }
        for (int row = 0; row < count; ++row) {
            const int top = height - 1 - (y + row);
            if (top % step) continue;
            auto* out = gray.data() + (top / step * scale + 8) * stride + 8;
            for (int x = 0; x < width; x += step) {
                const auto& p = pixels[row * width + x];
                const auto value = uint8_t((77 * p.rgbRed + 150 * p.rgbGreen + 29 * p.rgbBlue) >> 8);
                std::fill_n(out + x / step * scale, scale, value);
            }
            for (int i = 1; i < scale; ++i) std::copy_n(out, stride - 16, out + i * stride);
        }
    }
    DeleteDC(dc);
    return ok;
}
}

Result Scan(HBITMAP bitmap) {
    BITMAP image{};
    if (!bitmap || !GetObjectW(bitmap, sizeof(image), &image)) return {Status::ImageError};
    const int w = image.bmWidth, h = image.bmHeight;
    if (w <= 0 || h <= 0 || w > 32768 || h > 32768 || int64_t(w) * h > 64000000)
        return {Status::ImageError};
    const int step = (std::max(w,h) + 2047) / 2048;
    const int scale = std::max(w,h) < 160 ? 3 : 1;
    const int width = (w + step - 1) / step * scale + 16;
    const int height = (h + step - 1) / step * scale + 16;
    std::vector<uint8_t> gray(size_t(width) * height, 255);
    if (!ReadGray(bitmap,w,h,step,scale,width,gray)) return {Status::ImageError};
    std::unique_ptr<quirc, decltype(&quirc_destroy)> decoder(quirc_new(), quirc_destroy);
    if (!decoder || quirc_resize(decoder.get(),width,height) < 0) return {Status::ImageError};
    std::optional<std::string> result;
    // Check both polarities even after a match to catch mixed light/dark codes.
    for (bool inverted : {false,true}) {
        auto* dst = quirc_begin(decoder.get(),nullptr,nullptr);
        std::transform(gray.begin(),gray.end(),dst,[=](uint8_t b){ return inverted ? uint8_t(255-b) : b; });
        quirc_end(decoder.get());
        for (int i = 0; i < quirc_count(decoder.get()); ++i) {
            quirc_code code{};
            quirc_data data{};
            quirc_extract(decoder.get(),i,&code);
            if (quirc_decode(&code,&data) != QUIRC_SUCCESS) {
                quirc_flip(&code);
                if (quirc_decode(&code,&data) != QUIRC_SUCCESS) continue;
            }
            std::string payload(reinterpret_cast<const char*>(data.payload),data.payload_len);
            if (result && *result != payload) return {Status::Multiple};
            result = std::move(payload);
        }
    }
    if (!result) return {Status::Missing};
    auto url = WebUrl(*result);
    if (url.empty()) return {Status::NotWeb};
    return {Status::Link,std::move(url)};
}
}
