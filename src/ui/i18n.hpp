#pragma once
// cpVICE - localization. English is primary; Brazilian Portuguese and Spanish are swappable
// at runtime from Settings > Language.
//
// Every menu item id has two keys:   "<id>"   -> label        "<id>.d" -> description
// Option lists use their own keys, e.g. "wld.weather.o.rain".
//
// Feature files declare their strings in a static table:
//   CPV_STRINGS(kStrings) = {
//     {"veh.god",   "Vehicle godmode",              "Veículo invencível",            "Vehículo invencible"},
//     {"veh.god.d", "Your vehicle takes no damage.", "Seu veículo não sofre dano.",   "Tu vehículo no recibe daño."},
//   };
// and register it inside their Build() with  i18n::Add(kStrings);
#include "../core/common.hpp"

namespace cpv::i18n {
enum class Lang : int { EN = 0, PT_BR = 1, ES = 2, Count };
struct Entry { const char* key; const char* en; const char* pt; const char* es; };

void Add(const Entry* e, size_t n);
template <size_t N> inline void Add(const Entry (&e)[N]) { Add(e, N); }

Lang Current();
void Set(Lang l);
const char* LangName(Lang l);   // "English", "Português (Brasil)", "Español"

// Lookup: current language -> English -> nullptr.
const char* Find(const char* key);
// Lookup with fallback to the key itself (never null).
const char* T(const char* key);
// printf-style formatted translation: F("tp.saved", slot) where the text has %d etc.
std::string F(const char* key, ...);
}  // namespace cpv::i18n

#define CPV_STRINGS(name) static const ::cpv::i18n::Entry name[]
