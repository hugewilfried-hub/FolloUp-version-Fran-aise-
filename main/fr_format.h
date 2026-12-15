#ifndef FR_FORMAT_H
#define FR_FORMAT_H

// Mise en forme des dates et heures à la française (version française de FolloUp).
// Remplace strftime, qui ne connaît que l'anglais (« Fri Jul 10 », « 2:05 PM »).

#include <cstdio>
#include <ctime>
#include <string>

namespace fr_format {

inline const char* WeekdayLong(int tm_wday)
{
    static constexpr const char* kNames[] = {"Dimanche", "Lundi", "Mardi", "Mercredi",
                                             "Jeudi", "Vendredi", "Samedi"};
    return (tm_wday >= 0 && tm_wday < 7) ? kNames[tm_wday] : "";
}

inline const char* WeekdayShort(int tm_wday)
{
    static constexpr const char* kNames[] = {"dim.", "lun.", "mar.", "mer.",
                                             "jeu.", "ven.", "sam."};
    return (tm_wday >= 0 && tm_wday < 7) ? kNames[tm_wday] : "";
}

inline const char* MonthShort(int tm_mon)
{
    static constexpr const char* kNames[] = {"janv.", "févr.", "mars", "avr.",
                                             "mai",   "juin",  "juil.", "août",
                                             "sept.", "oct.",  "nov.",  "déc."};
    return (tm_mon >= 0 && tm_mon < 12) ? kNames[tm_mon] : "";
}

// « ven. 10 juil. »
inline std::string ShortDate(const std::tm& tm)
{
    return std::string(WeekdayShort(tm.tm_wday)) + " " + std::to_string(tm.tm_mday) + " " +
           MonthShort(tm.tm_mon);
}

// « 10 juil. 2026 »
inline std::string LongDate(const std::tm& tm)
{
    return std::to_string(tm.tm_mday) + " " + MonthShort(tm.tm_mon) + " " +
           std::to_string(tm.tm_year + 1900);
}

// « 14:05 »
inline std::string Time24(const std::tm& tm)
{
    char buffer[16] = {};
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d", tm.tm_hour % 100, tm.tm_min % 100);
    return buffer;
}

}  // namespace fr_format

#endif  // FR_FORMAT_H
