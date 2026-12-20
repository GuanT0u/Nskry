#include "nskry_ui_preferences.h"
#include "qr_scan.h"
#include <shellapi.h>

using namespace nskry::qr;
using nskry::plugin_ui::Text;

extern "C" NSKRY_API const NskryPluginInfo* NSKRY_CALL nskry_plugin_info() {
    static const NskryPluginInfo info{sizeof(info), NSKRY_PLUGIN_API_VERSION, L"QR Code", L"nskry-qr",
        L"0.1.0", L"Nscry Team", L"Open a web link from a QR code", nullptr,
        NSKRY_CAP_TOOLBAR_ACTION | NSKRY_CAP_NO_HOST_D3D, {}};
    return &info;
}
extern "C" NSKRY_API int32_t NSKRY_CALL nskry_plugin_init(const NskryHostContext* ctx) {
    return ctx && ctx->apiVersion == NSKRY_PLUGIN_API_VERSION && ctx->structSize >= NSKRY_HOST_CONTEXT_API2_BASE_SIZE;
}
extern "C" NSKRY_API void NSKRY_CALL nskry_plugin_shutdown() {}
extern "C" NSKRY_API void NSKRY_CALL nskry_plugin_set_ui_preferences_v1(const NskryUiPreferencesV1* ui) {
    nskry::plugin_ui::SetPreferences(ui);
}

extern "C" NSKRY_API void NSKRY_CALL nskry_plugin_execute(const NskryHostContext* ctx) {
    if (!ctx || ctx->structSize < NSKRY_HOST_CONTEXT_API2_BASE_SIZE || ctx->apiVersion != NSKRY_PLUGIN_API_VERSION) return;
    const auto notify = [&](const wchar_t* message) {
        if (ctx->showNotification) ctx->showNotification(message, 3500);
    };
    try {
        const auto result = Scan(ctx->capturedBitmap);
        switch (result.status) {
        case Status::Missing:
            return notify(Text(L"No QR code found. Select the entire code.", L"未识别到二维码，请框选完整的二维码。"));
        case Status::Multiple:
            return notify(Text(L"Select just one QR code.", L"识别到多个二维码，请只框选其中一个。"));
        case Status::NotWeb:
            return notify(Text(L"This QR code does not contain a valid HTTP or HTTPS link.", L"该二维码不包含有效的 HTTP 或 HTTPS 网页链接。"));
        case Status::Link: {
            SHELLEXECUTEINFOW request{sizeof(request)};
            request.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_ASYNCOK;
            request.lpVerb = L"open";
            request.lpFile = result.url.c_str();
            request.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&request))
                notify(Text(L"Could not open the default browser.", L"无法打开默认浏览器，请检查浏览器设置。"));
            return;
        }
        case Status::ImageError: break;
        }
    } catch (...) {}
    notify(Text(L"Could not read the selection. Try a smaller area.", L"无法读取选区，请缩小范围后重试。"));
}
