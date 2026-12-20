#include "gif_encoder.h"
#include "gif_palette.h"

#include <array>
#include <cstring>
#include <shlwapi.h>
#include <wrl/implements.h>

namespace {
// Borrowed for the synchronous WIC scaler and converter only. Neither the
// palette nor the encoder retains the source after Quantize returns.
class FrameSource final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IWICBitmapSource> {
    const BYTE *data;
    UINT width, height;

  public:
    FrameSource(const BYTE *pixels, UINT w, UINT h) : data(pixels), width(w), height(h) {}
    HRESULT STDMETHODCALLTYPE GetSize(UINT *w, UINT *h) override {
        if (!w || !h)
            return E_POINTER;
        *w = width;
        *h = height;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelFormat(WICPixelFormatGUID *format) override {
        if (!format)
            return E_POINTER;
        *format = GUID_WICPixelFormat32bppBGRA;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetResolution(double *x, double *y) override {
        if (!x || !y)
            return E_POINTER;
        *x = *y = 96;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CopyPalette(IWICPalette *) override { return WINCODEC_ERR_PALETTEUNAVAILABLE; }
    HRESULT STDMETHODCALLTYPE CopyPixels(const WICRect *rect, UINT stride, UINT size, BYTE *out) override {
        const WICRect area = rect ? *rect : WICRect{0, 0, int(width), int(height)};
        if (!out || area.X < 0 || area.Y < 0 || area.Width <= 0 || area.Height <= 0 ||
            area.X > int(width) - area.Width || area.Y > int(height) - area.Height)
            return E_INVALIDARG;
        const UINT bytes = UINT(area.Width) * 4;
        if (stride < bytes || uint64_t(stride) * (area.Height - 1) + bytes > size)
            return WINCODEC_ERR_INSUFFICIENTBUFFER;
        const BYTE *src = data + (size_t(area.Y) * width + area.X) * 4;
        if (stride == bytes && bytes == width * 4)
            memcpy(out, src, size_t(bytes) * area.Height);
        else
            for (int y = 0; y < area.Height; ++y)
                memcpy(out + size_t(y) * stride, src + size_t(y) * width * 4, bytes);
        return S_OK;
    }
};
} // namespace
namespace nskry::record {
void GifEncoder::Open(const std::wstring &path, UINT width, UINT height, volatile LONG *created) {
    if (m_encoder || width < 2 || height < 2 || width > 960 || height > 960 ||
        uint64_t(width) * height > 960 * 540)
        winrt::throw_hresult(E_INVALIDARG);
    Initialize(path, width, height, created);
}
void GifEncoder::OpenComparison(const std::wstring &path, UINT width, UINT height, volatile LONG *created) {
    if (m_encoder || !width || !height || width > 32767 || height > 32767 || uint64_t(width) * height > 16777216)
        winrt::throw_hresult(E_INVALIDARG);
    m_limit = 2;
    Initialize(path, width, height, created);
}
void GifEncoder::Initialize(const std::wstring &path, UINT width, UINT height, volatile LONG *created) {
    m_factory = winrt::create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
    winrt::check_hresult(SHCreateStreamOnFileEx(path.c_str(), STGM_WRITE | STGM_SHARE_EXCLUSIVE | STGM_FAILIFTHERE,
                                                FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, m_stream.put()));
    InterlockedExchange(created, 1);
    winrt::check_hresult(m_factory->CreateEncoder(GUID_ContainerFormatGif, nullptr, m_encoder.put()));
    winrt::check_hresult(m_encoder->Initialize(m_stream.get(), WICBitmapEncoderNoCache));
    winrt::check_hresult(m_factory->CreatePalette(m_palette.put()));
    winrt::com_ptr<IWICMetadataQueryWriter> metadata;
    winrt::check_hresult(m_encoder->GetMetadataQueryWriter(metadata.put()));
    // Netscape looping extension, copied synchronously by WIC.
    BYTE application[] = {'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0'};
    BYTE data[] = {3, 1, 0, 0, 0};
    PROPVARIANT v{};
    v.vt = VT_UI1 | VT_VECTOR;
    v.caub = {sizeof(application), application};
    winrt::check_hresult(metadata->SetMetadataByName(L"/appext/application", &v));
    v.caub = {sizeof(data), data};
    winrt::check_hresult(metadata->SetMetadataByName(L"/appext/data", &v));
    m_width = width;
    m_height = height;
    m_indices.resize(uint64_t(width) * height);
}
void GifEncoder::Write(const uint8_t *bgra, int64_t time, int64_t duration) {
    if (!m_encoder || m_finalized || !bgra || time < m_end || duration <= 0 ||
        time > 120LL * 10000000 - duration || m_frames >= m_limit)
        winrt::throw_hresult(E_INVALIDARG);
    STATSTG stat{};
    winrt::check_hresult(m_stream->Stat(&stat, STATFLAG_NONAME));
    if (stat.cbSize.QuadPart >= 128ULL * 1024 * 1024)
        winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
    uint64_t signature = 14695981039346656037ULL;
    for (size_t i = 0; i < 32; ++i) {
        uint32_t pixel{};
        memcpy(&pixel, bgra + (i * (m_indices.size() - 1) / 31) * 4, sizeof(pixel));
        signature = (signature ^ pixel) * 1099511628211ULL;
    }
    const bool similar = m_frames && signature == m_signature;
    m_signature = signature;
    // The signature only avoids cache copies in obvious animation. Exact
    // comparison is always required to reuse a palette; hash collisions cannot
    // cause incorrect pixels. Cache and indices must belong to the same frame.
    if (!similar || !m_havePrevious || memcmp(m_previous.data(), bgra, m_previous.size())) {
        Quantize(bgra);
        m_havePrevious = similar && m_frames + 1 < m_limit;
        if (m_havePrevious) {
            m_previous.resize(m_indices.size() * 4);
            memcpy(m_previous.data(), bgra, m_previous.size());
        }
    }
    winrt::com_ptr<IWICBitmapFrameEncode> frame;
    winrt::check_hresult(m_encoder->CreateNewFrame(frame.put(), nullptr));
    winrt::check_hresult(frame->Initialize(nullptr));
    winrt::check_hresult(frame->SetSize(m_width, m_height));
    WICPixelFormatGUID format = GUID_WICPixelFormat8bppIndexed;
    winrt::check_hresult(frame->SetPixelFormat(&format));
    if (format != GUID_WICPixelFormat8bppIndexed)
        winrt::throw_hresult(E_UNEXPECTED);
    winrt::check_hresult(frame->SetPalette(m_palette.get()));
    winrt::com_ptr<IWICMetadataQueryWriter> metadata;
    winrt::check_hresult(frame->GetMetadataQueryWriter(metadata.put()));
    const auto end = (time + duration + 50000) / 100000;
    PROPVARIANT v{};
    v.vt = VT_UI2;
    v.uiVal = USHORT(std::clamp(end - m_delayEnd, int64_t(1), int64_t(65535)));
    winrt::check_hresult(metadata->SetMetadataByName(L"/grctlext/Delay", &v));
    v.vt = VT_UI1;
    v.bVal = 1;
    winrt::check_hresult(metadata->SetMetadataByName(L"/grctlext/Disposal", &v));
    winrt::check_hresult(frame->WritePixels(m_height, m_width, UINT(m_indices.size()), m_indices.data()));
    winrt::check_hresult(frame->Commit());
    m_delayEnd = end;
    m_end = time + duration;
    ++m_frames;
}
void GifEncoder::Quantize(const uint8_t *bgra) {
    std::array<uint32_t, 256> exact{};
    uint32_t count{};
    if (ExactGifPalette(bgra, m_indices.size(), m_indices.data(), exact, count)) {
        winrt::check_hresult(m_palette->InitializeCustom(exact.data(), count));
    } else {
        auto bitmap = Microsoft::WRL::Make<FrameSource>(bgra, m_width, m_height);
        if (!bitmap)
            winrt::throw_hresult(E_OUTOFMEMORY);
        // Bound palette analysis to 256x256; mapping still uses original pixels.
        // Local palettes preserve dark neutral tones and scene-specific colors,
        // unlike the old RGB332 truncation (only four blue values).
        winrt::com_ptr<IWICBitmapScaler> sample;
        winrt::check_hresult(m_factory->CreateBitmapScaler(sample.put()));
        const double scale = (std::min)(1.0, 256.0 / (std::max)(m_width, m_height));
        winrt::check_hresult(sample->Initialize(bitmap.Get(), (std::max)(1u, UINT(m_width * scale)),
                                                (std::max)(1u, UINT(m_height * scale)),
                                                WICBitmapInterpolationModeFant));
        winrt::check_hresult(m_palette->InitializeFromBitmap(sample.get(), 256, FALSE));
        winrt::com_ptr<IWICFormatConverter> indexed;
        winrt::check_hresult(m_factory->CreateFormatConverter(indexed.put()));
        winrt::check_hresult(indexed->Initialize(bitmap.Get(), GUID_WICPixelFormat8bppIndexed,
                                                 WICBitmapDitherTypeNone, m_palette.get(), 0,
                                                 WICBitmapPaletteTypeCustom));
        // Bound temporary BGRA conversion to roughly 256 KiB per strip.
        const UINT rows = (std::max)(1u, 65536u / m_width);
        for (UINT y = 0; y < m_height; y += rows) {
            WICRect strip{0, int(y), int(m_width), int((std::min)(rows, m_height - y))};
            winrt::check_hresult(indexed->CopyPixels(&strip, m_width, m_width * strip.Height,
                                                     m_indices.data() + size_t(y) * m_width));
        }
        // WIC's indexed converter can collapse exact neutral grays to another
        // palette entry. Map neutral grays explicitly using the actual local palette.
        std::array<WICColor, 256> colors{};
        UINT actual{};
        winrt::check_hresult(m_palette->GetColors(256, colors.data(), &actual));
        std::array<uint8_t, 256> grays{};
        for (UINT value = 0; value < 256; ++value) {
            unsigned best = UINT_MAX;
            for (UINT j = 0; j < actual; ++j) {
                const int b = int(colors[j] & 255) - int(value), g = int((colors[j] >> 8) & 255) - int(value),
                          r = int((colors[j] >> 16) & 255) - int(value);
                const unsigned error = b * b + g * g + r * r;
                if (error < best) {
                    best = error;
                    grays[value] = uint8_t(j);
                }
            }
        }
        for (size_t i = 0; i < m_indices.size(); ++i) {
            const auto *p = bgra + i * 4;
            if (p[0] == p[1] && p[1] == p[2])
                m_indices[i] = grays[p[0]];
        }
    }
}
void GifEncoder::Finalize() {
    if (!m_encoder || !m_frames || m_finalized)
        winrt::throw_hresult(E_UNEXPECTED);
    winrt::check_hresult(m_encoder->Commit());
    winrt::check_hresult(m_stream->Commit(STGC_DEFAULT));
    m_finalized = true;
}
} // namespace nskry::record
