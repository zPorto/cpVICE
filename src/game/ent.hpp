#pragma once
// cpVICE - engine entities, components and proven game functions.
//
// GTA VI keeps game objects in an entity-component store. Mapped on 1.0.2.1 and checked against the
// game binary:
//  * The local player entity pointer lives at image+0xAB56E38 (qword, ~1,800 game reads).
//  * An entity's 32-bit id is at entity+0x9C: kind = (id >> 17) & 0x1F, slot = id & 0x1FFFF
//    (0x1FFFF = none). Kind 3 is the player.
//  * Per kind there is a component directory in game globals: u32 count (component types),
//    u16 index map (slot*count + component -> row, 0xFFFF = none) and a {array, stride} pair
//    per component type. Component(e, c) = array[c] + row * stride[c].
// Every read is fault-safe; anything implausible returns 0.
//
// Script thread only, unless marked [any thread].
#include "game.hpp"

namespace cpv::ent {

// Plausible user-mode pointer (what the game's own pointers look like). [any thread]
inline bool Ok(uintptr_t p) { return p >= 0x10000 && p - 0x10000 <= 0x7FFFFFFEFFFEull && (p & 3) == 0; }

uint32_t Id(uintptr_t e);                         // entity+0x9C, 0 if unreadable
inline int Kind(uint32_t id) { return (int)((id >> 17) & 0x1F); }
inline uint32_t Slot(uint32_t id) { return id & 0x1FFFF; }
constexpr int kKindPlayer = 3;

uintptr_t LocalPlayer();                          // local player entity, 0 while loading
uintptr_t Component(uintptr_t e, int component);  // 0 if the entity has none
// Same, also giving the component's size (its array stride). Count(): component types of e's kind.
uintptr_t Component(uintptr_t e, int component, uint32_t* size);
int ComponentCount(uintptr_t e);

// Component indices on the player entity.
namespace C {
constexpr int Inventory = 0x26;   // +0x18 -> item store (money, items, ammo)
}

// A game function at a fixed RVA, byte-proven against `proof` (IDA style) once and cached by
// name. Returns 0 (and logs once) if the bytes differ, so the feature stays off.
uintptr_t Fn(const char* name, uint32_t rva, std::string_view proof);

// Calls a game function inside an SEH guard. Integer/pointer arguments only (up to 8).
// Returns false if it faulted. ret receives RAX.
bool Call(uintptr_t fn, uint64_t* ret, std::initializer_list<uint64_t> args);
template <class... A> bool Invoke(uintptr_t fn, uint64_t* ret, A... a) {
  return Call(fn, ret, {(uint64_t)a...});
}
// Same as Call for functions taking exactly 10 integer/pointer arguments (6 on the stack).
bool Call10(uintptr_t fn, uint64_t* ret, const uint64_t (&args)[10]);

// Fault-safe typed helpers on engine memory.
template <class T> T Rd(uintptr_t a, T def = T{}) { return mem::GetOr<T>(a, def); }
inline uintptr_t RdPtr(uintptr_t a) { uintptr_t p = mem::GetOr<uintptr_t>(a, 0); return Ok(p) ? p : 0; }

}  // namespace cpv::ent
