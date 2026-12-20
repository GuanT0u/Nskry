#include "interop/element_hit_test.h"
#include <objbase.h>
#include <UIAutomation.h>
#include <utility>
#include <wrl/client.h>

namespace nskry {
namespace {
using Microsoft::WRL::ComPtr;
std::atomic<bool> requestActive{};

void FindContainers(ElementHitTest& request) {
    ComPtr<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(automation.GetAddressOf())))) return;
    ComPtr<IUIAutomation2> timed;
    if (SUCCEEDED(automation.As(&timed))) {
        timed->put_ConnectionTimeout(150);
        timed->put_TransactionTimeout(200);
    }
    ComPtr<IUIAutomationElement> element;
    if (FAILED(automation->ElementFromHandle(request.window, element.GetAddressOf())) || !element) return;
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(automation->get_RawViewWalker(walker.GetAddressOf())) || !walker) return;

    request.containers.push_back(request.bounds);
    const auto deadline = GetTickCount64() + 220;
    for (int depth = 0; depth < 28 && GetTickCount64() < deadline; ++depth) {
        ComPtr<IUIAutomationElement> child, best;
        RECT bestRect{};
        long long bestArea{};
        walker->GetFirstChildElement(element.Get(), child.GetAddressOf());
        for (int siblings = 0; child && siblings < 256 && GetTickCount64() < deadline; ++siblings) {
            RECT rect{}, clipped{};
            if (SUCCEEDED(child->get_CurrentBoundingRectangle(&rect)) &&
                IntersectRect(&clipped, &rect, &request.containers.back()) && PtInRect(&clipped, request.point)) {
                BOOL offscreen{};
                if (SUCCEEDED(child->get_CurrentIsOffscreen(&offscreen)) && !offscreen) {
                    const auto area = 1LL * (clipped.right - clipped.left) * (clipped.bottom - clipped.top);
                    if (!best || area < bestArea) {
                        best = child;
                        bestRect = clipped;
                        bestArea = area;
                    }
                }
            }
            ComPtr<IUIAutomationElement> next;
            walker->GetNextSiblingElement(child.Get(), next.GetAddressOf());
            child = std::move(next);
        }
        if (!best) break;
        if (!EqualRect(&bestRect, &request.containers.back())) request.containers.push_back(bestRect);
        element = std::move(best);
    }
}

void CALLBACK Resolve(PTP_CALLBACK_INSTANCE, void* context) {
    const std::unique_ptr<std::shared_ptr<ElementHitTest>> owner(
        static_cast<std::shared_ptr<ElementHitTest>*>(context));
    auto& request = **owner;
    const auto initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(initialized)) {
        try { FindContainers(request); } catch (...) { request.containers.clear(); }
        CoUninitialize();
    }
    request.ready.store(true, std::memory_order_release);
    requestActive.store(false, std::memory_order_release);
}
} // namespace

std::shared_ptr<ElementHitTest> RequestElementHitTest(HWND window, POINT point, RECT bounds) {
    auto request = std::make_shared<ElementHitTest>();
    request->window = window;
    request->point = point;
    request->bounds = bounds;
    auto context = std::make_unique<std::shared_ptr<ElementHitTest>>(request);
    if (requestActive.exchange(true, std::memory_order_acq_rel)) return {};
    // The callback owns its context independently of the overlay HWND.
    auto* raw = context.release();
    if (!TrySubmitThreadpoolCallback(Resolve, raw, nullptr)) {
        delete raw;
        requestActive.store(false, std::memory_order_release);
        return {};
    }
    return request;
}

} // namespace nskry
