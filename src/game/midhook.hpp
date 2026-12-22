#pragma once
// Mid-function hooks: a 5-byte jmp at an arbitrary instruction boundary into a generated stub
// that saves the integer registers, flags and xmm0-5, calls a C++ callback with the saved
// register block, restores everything and resumes with the displaced ("stolen") instructions.
//
// * The site is byte-proven before anything is written (pattern must match at the site).
// * Stolen instructions are relocated: rip-relative operands and rel8/rel32 branches are
//   re-encoded for the stub (rel8 branches are widened). Branches back into the stolen range
//   are refused.
// * The callback runs inside __try/__except: a fault in it is logged and swallowed, and after
//   16 faults the hook disables itself (it stays installed but goes straight to the original).
// * Removal puts the original bytes back. The stub page is kept (a thread may still be inside
//   it) but is switched off first, so it never calls back into cpVICE after removal.
#include "game.hpp"

namespace cpv::midhook {

// Register block as the stub pushes it (callback gets a pointer to this; writes are kept).
struct Ctx {
  uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
  uint64_t rdi, rsi, rbp, rbx, rdx, rcx, rax;
  uint64_t rflags;
  // rsp at the hooked instruction (before the stub pushed anything).
  uintptr_t Rsp() const { return reinterpret_cast<uintptr_t>(this) + sizeof(Ctx); }
};
static_assert(sizeof(Ctx) == 0x80, "midhook::Ctx layout");

using Callback = void (*)(Ctx* ctx);

enum class Order {
  CallbackFirst,   // callback, then the stolen instructions (sees state before the site)
  OriginalFirst,   // stolen instructions, then the callback (sees their results)
};

// Install a hook at `site`, displacing exactly `stolen` bytes (5..32, must end on an
// instruction boundary). `proof` is an IDA-style pattern checked at `site` (may be longer
// than `stolen`). Returns false (and logs why) if anything does not check out.
bool Install(const char* name, uintptr_t site, size_t stolen, std::string_view proof, Callback cb,
             Order order = Order::CallbackFirst);
// Callback on/off without touching the code (cheap; the stub stays in place).
void Enable(const char* name, bool on);
bool Has(const char* name);
void Remove(const char* name);
void RemoveAll();   // owners call Remove/RemoveAll from their unload handler

}  // namespace cpv::midhook
