#pragma once
// cpVICE - game image, memory, hooks, natives and script-thread access.
//
// How the engine is reached (reverse engineered from the reference trainer):
//  * The recomp hosts (larp/vodka/victory/...) manually map the Xbox title
//    game_scarlett_master.exe into their own process. game::Base() is that mapping.
//  * Script natives are found by walking the title's .pdata: a native handler starts with
//    `cmp dword ptr [rcx+10h],0 ; js err` and its `err:` stub does `mov r64, <hash64>`.
//    That yields ~6800 hash -> handler pairs (native::Get).
//  * A handler takes one argument: native::Context*  { u64* args; void* ret; i32 status }.
//    Every argument occupies one 8-byte slot (floats in the low 32 bits). Vectors are
//    returned as 16 bytes (x,y,z,w floats). Handlers take the game's native lock themselves.
//  * Natives must be called on the game's script thread: cpVICE detours the script-thread
//    update (RVA 0x4F677A0) and runs script::Run / script::Every jobs right after it.
#include "../core/common.hpp"

namespace cpv::game {
uintptr_t Base();               // mapped title image base (0 until located)
size_t Size();                  // SizeOfImage
bool Ready();                    // image located + natives resolved + script hook live
inline uintptr_t Rva(uint32_t rva) { return Base() ? Base() + rva : 0; }
bool InImage(uintptr_t a);
bool InText(uintptr_t a);       // inside the title's .text
}  // namespace cpv::game

namespace cpv::mem {
// All reads/writes are fault-safe (SEH). They return false instead of crashing.
bool Read(uintptr_t addr, void* dst, size_t n);
bool Write(uintptr_t addr, const void* src, size_t n);       // also unprotects code pages
template <class T> std::optional<T> Get(uintptr_t a) { T v{}; if (Read(a, &v, sizeof(T))) return v; return std::nullopt; }
template <class T> T GetOr(uintptr_t a, T def) { T v{}; return Read(a, &v, sizeof(T)) ? v : def; }
template <class T> bool Put(uintptr_t a, const T& v) { return Write(a, &v, sizeof(T)); }
// Follow a pointer chain: base -> [base+o0] -> [..+o1] ...; last offset is added, not dereferenced.
uintptr_t Chain(uintptr_t base, std::initializer_list<ptrdiff_t> offs);

// IDA-style byte proof: "48 8B 05 ?? ?? ?? ?? C3". True if bytes at addr match.
bool Match(uintptr_t addr, std::string_view pattern);
// Scan the title's .text (or [start,start+len)) for an IDA-style pattern. 0 if not found.
uintptr_t Scan(std::string_view pattern, uintptr_t start = 0, size_t len = 0);
// rel32 helpers: E8/E9 call/jmp -> RelTarget(a,1,5); lea/mov rip-rel -> RelTarget(a,3,7).
uintptr_t RelTarget(uintptr_t insn, int dispOffset, int insnLen);
inline uintptr_t CallTarget(uintptr_t e8) { return RelTarget(e8, 1, 5); }

// Reversible byte patch (restored automatically at unload).
class Patch {
 public:
  bool Apply(uintptr_t addr, const std::vector<uint8_t>& bytes, const char* expect = nullptr);
  void Restore();
  bool Active() const { return addr_ != 0; }
  ~Patch();
 private:
  uintptr_t addr_ = 0;
  std::vector<uint8_t> orig_;
};
}  // namespace cpv::mem

namespace cpv::hook {
// Inline detour (MinHook). Name is for logs. Hooks are removed on unload.
bool Create(const char* name, uintptr_t target, void* detour, void** original, bool enable = true);
bool Enable(const char* name, bool on);
void Remove(const char* name);
bool Has(const char* name);
}  // namespace cpv::hook

namespace cpv::native {
struct Context {
  uint64_t* args;
  void* ret;
  int32_t status;  // must be >= 0
  int32_t pad;
  uint64_t reserved[6];
};
using Handler = void(__fastcall*)(Context*);

Handler Get(uint64_t hash);  // nullptr if the game has no such native
inline bool Has(uint64_t h) { return Get(h) != nullptr; }
size_t Count();

// Byte-proof the handler: Get(hash) and Match(handler, pattern). Logs on mismatch.
uintptr_t Proven(uint64_t hash, std::string_view pattern = {});
// Follow the E8 call located `offset` bytes into the handler (after optional proof).
uintptr_t Inner(uint64_t hash, int offset, std::string_view pattern = {});

// Raw invoke. Script thread only. Returns false if missing or it faulted.
bool InvokeRaw(uint64_t hash, uint64_t* args, int argc, void* ret);

// ARGUMENT LAYOUT (verified on the game's handlers): arguments are packed one after the
// other at 8-byte alignment. Scalars (int/bool/float/pointer/hash) take 8 bytes; 16-byte
// values (Vec3 = x,y,z,w floats and entity Handles) are stored inline and take 16 bytes.
// e.g. handler reads  [rax]=int, [rax+8..+0x18]=Vec3, [rax+0x18]=float.
// Always check the handler's reads (tools/nat.sh) before writing a call.
namespace detail {
template <class T> constexpr size_t SlotSize() { return sizeof(T) == 16 ? 16 : 8; }
template <class T> inline void Put(uint8_t* p, T v) {
  if constexpr (sizeof(T) == 16) { std::memcpy(p, &v, 16); }
  else if constexpr (std::is_same_v<T, float>) { std::memcpy(p, &v, 4); }
  else if constexpr (std::is_same_v<T, double>) { float f = (float)v; std::memcpy(p, &f, 4); }
  else if constexpr (std::is_pointer_v<T>) { uint64_t s = (uint64_t)(uintptr_t)v; std::memcpy(p, &s, 8); }
  else if constexpr (std::is_same_v<T, bool>) { uint64_t s = v ? 1 : 0; std::memcpy(p, &s, 8); }
  else if constexpr (std::is_enum_v<T> || std::is_signed_v<T>) { int64_t s = (int64_t)v; std::memcpy(p, &s, 8); }
  else { uint64_t s = (uint64_t)v; std::memcpy(p, &s, 8); }
}
}  // namespace detail

// Typed invoke: Call<Handle>(0xHASH, ped, 1.0f, true). R may be void, bool, int, uint32_t,
// float, uint64_t, pointer, Vec3 or Handle. Script thread only; returns R{} on failure.
// NOTE: a bool/int return is read from the first bytes of the return buffer: use the width
// the handler writes (mov [rax],eax -> int/uint32_t, mov [rax],al -> bool).
template <class R = void, class... A> R Call(uint64_t hash, A... a) {
  constexpr size_t total = (detail::SlotSize<A>() + ... + 0);
  alignas(16) uint8_t args[total + 16] = {};
  size_t off = 0;
  ((detail::Put<A>(args + off, a), off += detail::SlotSize<A>()), ...);
  alignas(16) uint8_t ret[64] = {};
  bool ok = InvokeRaw(hash, reinterpret_cast<uint64_t*>(args), (int)sizeof...(A), ret);
  if constexpr (std::is_void_v<R>) { (void)ok; return; }
  else {
    R r{};
    if (ok) std::memcpy(&r, ret, sizeof(R));
    return r;
  }
}
}  // namespace cpv::native

namespace cpv::script {
using Job = std::function<void()>;
// Queue a job for the next script tick (runs once, on the game's script thread).
void Run(Job job);
// Run every script tick while registered. Returns an id usable with Stop().
int Every(const char* name, Job fn);
void Stop(int id);
bool OnThread();        // true while executing inside a script job
uint64_t Ticks();       // script ticks since hook went live
// Run a job and block the caller (non-script thread) until done or timeout.
bool RunSync(Job job, uint32_t timeoutMs = 1000);
}  // namespace cpv::script
