#pragma once

#include "core/json.h"
#include <type_traits>
#include <utility>

namespace nskry {

struct CapturePreferences {
    bool detectElements{};
    bool pipReturnOnDoubleClick{};
    bool floatingHoverFade{};
    bool snapPaddingEnabled{};
    bool snapBackdropEnabled{};
    bool snapPaddingToolbar{};
    int numberStyle{}; // Circle, square, diamond. Applies to new markers.
    int pipCorner{}; // 0 = off, 1 = bottom left, then bottom right, top left, top right.
    int floatingFadeDelay = 400;
    int floatingFadeOpacity = 45;
    int snapPadding{};
    int snapBackdropColor = 0xFFFFFF;
    std::wstring filenameTemplate = L"screenshot";
    bool operator==(const CapturePreferences&) const = default;
};

template<class Preferences, class Field>
bool CapturePreferenceFields(Preferences& p, Field field) {
    return field(L"detectElements", p.detectElements) &&
        field(L"pipReturnOnDoubleClick", p.pipReturnOnDoubleClick) &&
        field(L"floatingHoverFade", p.floatingHoverFade) &&
        field(L"snapPaddingEnabled", p.snapPaddingEnabled) &&
        field(L"snapBackdropEnabled", p.snapBackdropEnabled) &&
        field(L"snapPaddingToolbar", p.snapPaddingToolbar) &&
        field(L"numberStyle", p.numberStyle, 0, 2) &&
        field(L"pipCorner", p.pipCorner, 0, 4) &&
        field(L"floatingFadeDelay", p.floatingFadeDelay, 0, 5000) &&
        field(L"floatingFadeOpacity", p.floatingFadeOpacity, 10, 100) &&
        field(L"snapPadding", p.snapPadding, 0, 200) &&
        field(L"snapBackdropColor", p.snapBackdropColor, 0, 0xFFFFFF) &&
        field(L"filenameTemplate", p.filenameTemplate);
}

inline json::Value EncodeCapturePreferences(const CapturePreferences& prefs) {
    json::Value::Object object;
    CapturePreferenceFields(prefs, [&]<class T>(const wchar_t* key, const T& value, auto...) {
        if constexpr (std::is_same_v<T, int>) object.emplace(key, json::Value(double(value)));
        else object.emplace(key, json::Value(value));
        return true;
    });
    return json::Value(std::move(object));
}

inline bool DecodeCapturePreferences(const json::Value& object, CapturePreferences& prefs) {
    if (!object.IsObject()) return false;
    auto next = prefs;
    const bool valid = CapturePreferenceFields(next, [&]<class T>(const wchar_t* key, T& value, auto... limits) {
        if (!object.Find(key)) return true;
        if constexpr (std::is_same_v<T, bool>) return object.GetBool(key, value);
        else if constexpr (std::is_same_v<T, int>) {
            const int range[]{limits...};
            unsigned raw{};
            if (!object.GetUnsigned(key, raw) || raw < unsigned(range[0]) || raw > unsigned(range[1])) return false;
            value = int(raw);
            return true;
        } else return object.GetString(key, value) && value.size() <= 160;
    });
    if (valid) prefs = std::move(next);
    return valid;
}

} // namespace nskry
