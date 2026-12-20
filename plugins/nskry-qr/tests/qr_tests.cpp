#include "qr_scan.h"
#include "qr_fixture.h"
#include "core/plugin_manifest.h"
#include "nskry_plugin.h"
#include <iostream>
#include <filesystem>
#include <algorithm>

using namespace nskry::qr;
int wmain(int argc, wchar_t **argv) {
    if (argc != 2)
        return 1;
    const std::filesystem::path root(argv[1]);
    nskry::PluginManifest manifest;
    if (!nskry::PluginManifest::LoadFromFile((root / L"manifest.json").wstring(), manifest) ||
        !manifest.toolbarAction || manifest.toolbarIcon.empty() || manifest.shortcuts.size() != 1 ||
        manifest.shortcuts[0].id != L"plugin.nskry-qr.launch" || !manifest.shortcuts[0].defaultShortcut.empty() ||
        manifest.shortcuts[0].kind != nskry::input::Kind::Global)
        return 2;
    auto dll = LoadLibraryW((root / manifest.entry).c_str());
    if (!dll)
        return 3;
    auto info = reinterpret_cast<decltype(&nskry_plugin_info)>(GetProcAddress(dll, "nskry_plugin_info"));
    if (!info || info()->id != manifest.id || info()->version != manifest.version ||
        !(info()->caps & NSKRY_CAP_NO_HOST_D3D))
        return 4;
    auto init = reinterpret_cast<decltype(&nskry_plugin_init)>(GetProcAddress(dll, "nskry_plugin_init"));
    auto execute = reinterpret_cast<decltype(&nskry_plugin_execute)>(GetProcAddress(dll, "nskry_plugin_execute"));
    auto shutdown =
        reinterpret_cast<decltype(&nskry_plugin_shutdown)>(GetProcAddress(dll, "nskry_plugin_shutdown"));
    static int notices = 0;
    NskryHostContext ctx{};
    ctx.structSize = sizeof(ctx);
    ctx.apiVersion = NSKRY_PLUGIN_API_VERSION;
    ctx.showNotification = [](const wchar_t *msg, int) {
        if (msg && *msg)
            ++notices;
    };
    if (!init || !execute || !shutdown || !init(&ctx))
        return 9;
    for (auto value :
         {"", "file:///C:/test", "javascript:alert(1)", "https:///bad", "data:text/plain,x", "http://a\\b",
          "https://user@example.org", "https://a b", "https://a\r\n", "http://", "https://a\"x", "https://%41/"})
        if (!WebUrl(value).empty())
            return 5;
    if (!WebUrl(std::string("https://a\0b", 11)).empty() || WebUrl("HTTP://example.org:8080/a%20b").empty())
        return 6;
    if (Scan(nullptr).status != Status::ImageError)
        return 7;
    for (int mode = 0; mode < 9; ++mode) {
        int w = mode == 8 ? 3840 : mode == 7 ? 50 : 512, h = mode == 8 ? 2160 : mode == 7 ? 50 : 256;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = mode == 1 ? h : -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        void *data{};
        auto bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &data, nullptr, 0);
        if (!bmp)
            return 8;
        auto pixels = static_cast<DWORD *>(data);
        std::fill_n(pixels, w * h, 0xffffff);
        auto draw = [&](auto &matrix, int offset, bool negative) {
            int n = int(std::size(matrix)), s = mode == 7 ? 1 : mode == 8 ? 12 : 6;
            for (int y = 0; y < n * s; ++y)
                for (int x = 0; x < n * s; ++x) {
                    const auto black = matrix[y / s][(mode == 2 ? n * s - 1 - x : x) / s] == '1';
                    const int xx = mode == 3 ? n * s - 1 - y : x, yy = mode == 3 ? x : y;
                    pixels[(yy + 6) * w + xx + offset] = black != negative ? 0 : 0xffffff;
                }
        };
        if (mode == 4)
            draw(text, 10, false);
        else if (mode != 5)
            draw(web, 8, mode == 6);
        if (mode == 0)
            draw(text, 290, false);
        auto result = Scan(bmp);
        const auto expected = mode == 0   ? Status::Multiple
                              : mode == 4 ? Status::NotWeb
                              : mode == 5 ? Status::Missing
                                          : Status::Link;
        if (result.status != expected ||
            (expected == Status::Link && result.url != L"https://example.org/scan?a=1&b=2#ok")) {
            std::cerr << "mode " << mode << " got " << int(result.status) << "\n";
            return 10 + mode;
        }
        if (expected != Status::Link) {
            ctx.capturedBitmap = bmp;
            const int before = notices;
            execute(&ctx);
            if (notices != before + 1)
                return 20 + mode;
        }
        if (!DeleteObject(bmp))
            return 30 + mode;
    }
    shutdown();
    FreeLibrary(dll);
    std::cout << "QR package, shortcuts, image variants and URL filtering passed.\n";
}
