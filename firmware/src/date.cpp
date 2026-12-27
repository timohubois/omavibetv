#include "date.h"

#include <stdio.h>
#include <string.h>

#ifdef ARDUINO
#include <pgmspace.h>
#else
#define PROGMEM
#define memcmp_P memcmp
#define memcpy_P memcpy
#endif

namespace tv {
namespace {
// Keep the names in flash. The display's text masks only cover ASCII.
struct Names {
    char language[3];
    char days[7][4]; // tm_wday starts on Sunday.
    char months[12][6];
};

const Names names[] PROGMEM = {
    {"en", {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"},
           {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"}},
    {"de", {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"},
           {"Jan", "Feb", "Maerz", "Apr", "Mai", "Jun", "Jul", "Aug", "Sep", "Okt", "Nov", "Dez"}},
    {"fr", {"dim", "lun", "mar", "mer", "jeu", "ven", "sam"},
           {"janv", "fevr", "mars", "avr", "mai", "juin", "juil", "aout", "sept", "oct", "nov", "dec"}},
    {"es", {"dom", "lun", "mar", "mie", "jue", "vie", "sab"},
           {"ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic"}},
    {"it", {"dom", "lun", "mar", "mer", "gio", "ven", "sab"},
           {"gen", "feb", "mar", "apr", "mag", "giu", "lug", "ago", "set", "ott", "nov", "dic"}},
};
} // namespace

void formatDate(char (&label)[32], const tm& date, const DateStyle& style, bool withYear) {
    if (date.tm_wday < 0 || date.tm_wday > 6 || date.tm_mon < 0 || date.tm_mon > 11) {
        label[0] = 0;
        return;
    }
    const Names* selected = names;
    for (const auto& entry : names) {
        if (memcmp_P(style.language, entry.language, sizeof(style.language)) == 0) {
            selected = &entry;
            break;
        }
    }

    char day[sizeof(selected->days[0])], month[sizeof(selected->months[0])];
    memcpy_P(day, selected->days[date.tm_wday], sizeof(day));
    memcpy_P(month, selected->months[date.tm_mon], sizeof(month));
    if (withYear) {
        const int year = date.tm_year + 1900;
        if (style.order == 2)
            snprintf(label, sizeof(label), "%04d-%02d-%02d", year, date.tm_mon + 1, date.tm_mday);
        else if (style.order == 1)
            snprintf(label, sizeof(label), "%s %02d, %04d", month, date.tm_mday, year);
        else
            snprintf(label, sizeof(label), "%02d%s %s %04d", date.tm_mday,
                     memcmp(style.language, "de", sizeof(style.language)) == 0 ? "." : "", month, year);
        return;
    }
    if (style.order == 2)
        snprintf(label, sizeof(label), "%s, %04d-%02d-%02d", day, date.tm_year + 1900,
                 date.tm_mon + 1, date.tm_mday);
    else if (style.order == 1)
        snprintf(label, sizeof(label), "%s, %s %02d", day, month, date.tm_mday);
    else
        snprintf(label, sizeof(label), "%s, %02d%s %s", day, date.tm_mday,
                 memcmp(style.language, "de", sizeof(style.language)) == 0 ? "." : "", month);
}
} // namespace tv
