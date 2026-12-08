#pragma once
#include <string>

namespace nskry {

enum class ReplacementCheck { Allow, Reject, Retry };

ReplacementCheck CheckTranslationReplacement(const std::wstring &id, const std::wstring &installed,
                                             const std::wstring &replacement, std::wstring &error);

} // namespace nskry
