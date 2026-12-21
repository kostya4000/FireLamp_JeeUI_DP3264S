#pragma once

#include <cstring>
#include <ctime>
#include <string>

// Localized date formatting shared by clock-like modules (Tetris clock, Flip
// Clock, ...): %A/%a weekday and %B/%b/%h month in Russian or English,
// full/short month name. The locale comes from the WebUI language.
namespace datefmt {

inline constexpr const char* const ru_wday_full[7] = {
    "Воскресенье", "Понедельник", "Вторник", "Среда", "Четверг", "Пятница", "Суббота"
};
inline constexpr const char* const ru_wday_short[7] = {
    "Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"
};
inline constexpr const char* const ru_mon_full[12] = {
    "января", "февраля", "марта", "апреля", "мая", "июня",
    "июля", "августа", "сентября", "октября", "ноября", "декабря"
};
inline constexpr const char* const ru_mon_short[12] = {
    "янв", "фев", "мар", "апр", "мая", "июн",
    "июл", "авг", "сен", "окт", "ноя", "дек"
};
inline constexpr const char* const en_wday_full[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
};
inline constexpr const char* const en_wday_short[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};
inline constexpr const char* const en_mon_full[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};
inline constexpr const char* const en_mon_short[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};

inline std::string formatLocalized(const char* fmt, const struct tm& t, bool ru, bool mon_full) {
    const char* const* wf = ru ? ru_wday_full : en_wday_full;
    const char* const* ws = ru ? ru_wday_short : en_wday_short;
    const char* const* mf = ru ? ru_mon_full : en_mon_full;
    const char* const* ms = ru ? ru_mon_short : en_mon_short;
    std::string out;
    out.reserve(std::strlen(fmt) + 32);
    for (const char* p = fmt; *p; ++p) {
        if (*p != '%' || !p[1]) { out += *p; continue; }
        char c = p[1];
        const char* rep = nullptr;
        switch (c) {
            case 'A': rep = wf[(t.tm_wday + 7) % 7]; break;
            case 'a': rep = ws[(t.tm_wday + 7) % 7]; break;
            case 'B': case 'b': case 'h':
                rep = mon_full ? mf[(t.tm_mon + 12) % 12] : ms[(t.tm_mon + 12) % 12];
                break;
            case '%': out += "%%"; ++p; continue;
        }
        if (rep) { out += rep; ++p; }
        else { out += '%'; out += c; ++p; }
    }
    return out;
}

} // namespace datefmt
