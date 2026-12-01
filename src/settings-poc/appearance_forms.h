#pragma once

#include "settings_forms.h"
#include "core/settings_style_fields.h"
#include <functional>

namespace nskry::settings_poc {
using ReadFields = std::function<json::Value::Object()>;
ReadFields AddAppearance(const Form& form, const json::Value& settings);
ReadFields AddInteraction(const Form& form, const json::Value& settings, HWND owner);
}
