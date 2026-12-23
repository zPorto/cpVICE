#pragma once
// cpVICE - small interfaces one feature file offers another (kept here so the menu rows of a
// feature can live in the section where users look for them, and the debug lab can watch the
// same game data the features use). Script thread unless marked otherwise.
#include "../core/common.hpp"

namespace cpv::qte {  // player/activity_bars.cpp
// Hold / mash prompt bars can rise but not drain (Unlimited stamina).
void HoldBars(bool on);
// Debug lab: remember the prompts that update, for Recent().
void Trace(bool on);
bool Covered();
struct LivePrompt { uintptr_t self; uint32_t vt; float fill; uint64_t age; const char* kind; };
// Prompts updated within `withinMs` while Trace is on. Any thread.
int Recent(LivePrompt* out, int max, uint64_t withinMs);
}  // namespace cpv::qte

namespace cpv::health {  // player/player_extra.cpp
bool Ready();                 // health record lookup proven
// Puts the local player's health back to its maximum (the health state is left alone).
// Returns 1 raised, 0 already full, -1 dead (left alone), -2 not readable.
int Refill();
uintptr_t Values();           // the health values block (+0x38 max, +0x40 current), 0 if unknown
uintptr_t Record();           // the health record (+0xA8 state), 0 if unknown
}  // namespace cpv::health

namespace cpv::stats {  // player/stats.cpp
uintptr_t SkillsBlock();      // training data of the character you play, 0 until found
void Locate();                // look it up now if it is not known yet (memory search in the background)
}  // namespace cpv::stats
