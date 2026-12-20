#pragma once
#include <string>

namespace nskry {
struct FilenameTokenOption {
    wchar_t token;
    const wchar_t* english;
    const wchar_t* chinese;

    std::wstring Label(bool useChinese) const {
        return std::wstring{L'%', token} + L"  " + (useChinese ? chinese : english);
    }
};

inline constexpr FilenameTokenOption FilenameTokenOptions[]{
    {L'Y', L"Year", L"年份"}, {L'm', L"Month", L"月份"}, {L'd', L"Day", L"日期"},
    {L'H', L"Hour (24-hour)", L"小时（24 小时制）"}, {L'M', L"Minute", L"分钟"}, {L'S', L"Second", L"秒"},
    {L'n', L"App name", L"应用名称"}, {L't', L"Short time code", L"简短时间码"},
    {L'y', L"Two-digit year", L"两位年份"}, {L'b', L"Short month name", L"月份简称"}, {L'B', L"Month name", L"月份全称"},
    {L'j', L"Day of year", L"一年中的第几天"}, {L'A', L"Weekday", L"星期全称"}, {L'a', L"Short weekday", L"星期简称"},
    {L'W', L"Week number", L"周数"}, {L'I', L"Hour (12-hour)", L"小时（12 小时制）"},
    {L'p', L"AM or PM", L"上午或下午"}, {L'Q', L"Quarter", L"季度"}, {L'%', L"Percent sign", L"百分号"}
};
} // namespace nskry
