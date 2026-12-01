#pragma once

#include "core/input_settings.h"
#include "core/json.h"
#include "core/window_visual_settings.h"
#include <type_traits>

namespace nskry::settings_wire {
namespace style_fields {
using json::Value;

// One field list for each DTO, used in both directions. Numeric values are
// checked before conversion and compared against the existing normalizers.
template<class S, class F>
bool VisualFields(S& s, F field) {
    return field(L"shadowEnabled", s.shadowEnabled) && field(L"cornersEnabled", s.cornersEnabled) &&
        field(L"shadowPreset", s.shadowPreset) && field(L"cornerPreset", s.cornerPreset) &&
        field(L"shadowOpacity", s.shadowOpacity) && field(L"shadowBlur", s.shadowBlur) &&
        field(L"shadowRange", s.shadowRange) && field(L"shadowOffset", s.shadowOffset) &&
        field(L"cornerMode", s.cornerMode) && field(L"cornerRadius", s.cornerRadius) &&
        field(L"cornerPercent", s.cornerPercent);
}

template<class S, class F>
bool InteractionFields(S& s, F field) {
    if (!field(L"defaultShape", s.defaultShape) || !field(L"dashed", s.dashed) ||
        !field(L"borderWidth", s.borderWidth) || !field(L"borderOpacity", s.borderOpacity) ||
        !field(L"borderColor", s.borderColor) || !field(L"cutStyle", s.cutStyle) ||
        !field(L"cutOpacity", s.cutOpacity) || !field(L"cutColor", s.cutColor) ||
        !field(L"cutEdges", s.cutEdges)) return false;
    for (size_t i = 0; i < s.cursors.size(); ++i) {
        const auto suffix = std::to_wstring(i);
        if (!field(L"cursorStyle" + suffix, s.cursors[i].style) ||
            !field(L"cursorFile" + suffix, s.cursors[i].file)) return false;
    }
    return true;
}

template<class T>
Value Encode(const T& value) {
    Value::Object result;
    const auto write = [&](std::wstring key, const auto& member) {
        using M = std::remove_cvref_t<decltype(member)>;
        if constexpr (std::is_same_v<M, bool> || std::is_same_v<M, std::wstring>)
            result.emplace(std::move(key), Value(member));
        else
            result.emplace(std::move(key), Value(static_cast<double>(member)));
        return true;
    };
    if constexpr (std::is_same_v<T, WindowVisualSettings>) VisualFields(value, write);
    else InteractionFields(value, write);
    return Value(std::move(result));
}

template<class T>
bool Decode(const Value& object, T& value) {
    const auto* members = object.AsObject();
    if (!members) return false;
    size_t readCount = 0;
    T next = value;
    const auto read = [&](std::wstring_view key, auto& member) {
        const auto* entry = object.Find(key);
        if (!entry) return true;
        ++readCount;
        using M = std::remove_reference_t<decltype(member)>;
        if constexpr (std::is_same_v<M, bool>) {
            return object.GetBool(key, member);
        } else if constexpr (std::is_same_v<M, std::wstring>) {
            return object.GetString(key, member) && member.size() < 32768 &&
                member.find(L'\0') == std::wstring::npos;
        } else {
            unsigned number{};
            if (!object.GetUnsigned(key, number) || number > 0xffffff) return false;
            member = static_cast<M>(number);
            return true;
        }
    };
    if constexpr (std::is_same_v<T, WindowVisualSettings>) {
        if (!VisualFields(next, read) || next != NormalizeVisualSettings(next) ||
            next.shadowPreset > VisualPreset::Custom || next.cornerPreset > VisualPreset::Custom ||
            next.cornerMode > CornerMode::Percent) return false;
    } else {
        if (!InteractionFields(next, read) || next != NormalizeInteractionStyle(next)) return false;
    }
    if (readCount != members->size()) return false;
    value = std::move(next);
    return true;
}
} // namespace style_fields
} // namespace nskry::settings_wire
