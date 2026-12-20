// Naruto Shippuden: Ultimate Ninja Storm Revolution, Default.xex 0.0.0.4 (title 4E4D0868, media
// 29E320A9), as pinned in disc-manifest.json. Hooks into the translated code, added as the port
// needs them.
#include "nunsr_pch.h"

#include <rex/logging/log_category.h>

#include <sched.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_set>

#include "renderer_options.h"

// The XDK Direct3D library waits for the GPU (ring buffer space, fences, the swap) in loops that
// call sub_827822E0 until the GPU has caught up. The check looks for a GPU hang and returns 1 to
// keep waiting, and pauses with db16cyc instructions, which translate to nothing, so a waiting
// thread would spin a host core. A check that says "keep waiting" yields during the first
// millisecond of a wait, so short waits end as soon as the GPU catches up, and sleeps 0.1 ms at a
// time after that. A check that comes more than 2 ms after the previous one starts a new wait.
// (The same check as Devil May Cry 4's sub_82161DA8, found here as the function with the most
// db16cyc, as the Storm 3 port found its own.)
namespace {
using Clock = std::chrono::steady_clock;
thread_local Clock::time_point g_gpu_wait_started;
thread_local Clock::time_point g_gpu_wait_last;
}  // namespace

REX_EXTERN(__imp__sub_827822E0);
REX_HOOK_RAW(sub_827822E0) {
  __imp__sub_827822E0(ctx, base);
  if (ctx.r3.u32 == 0) {
    return;
  }
  const Clock::time_point now = Clock::now();
  if (now - g_gpu_wait_last > std::chrono::milliseconds(2)) {
    g_gpu_wait_started = now;
  }
  g_gpu_wait_last = now;
  if (now - g_gpu_wait_started < std::chrono::milliseconds(1)) {
    sched_yield();
  } else {
    const timespec pause = {0, 100000};
    nanosleep(&pause, nullptr);
  }
}

// Textures missing around a match. sub_8283D7B0 and sub_8283D4F0 set up one model draw each (two
// kinds of material). Both walk the draw's texture bindings (24-byte records from +32 of the
// material at +16 of the draw, count in its +10), resolve each through sub_8282B0B0 (a locked
// look-up of the texture's key in the global table at 0x8239AA80, cached in the record with flag
// 0x4000) and call a method of the result without a check. On the Mac, COM VS COM matches crashed
// there twice, once in each, as a match ended and as the next began: a null read, so a texture had
// already left the table, or not yet entered it, while a model drew with it (the threads run with
// other timings than on the console). The textures are resolved here first, as the functions
// themselves do first, and a draw with one missing is skipped for that frame.
REX_EXTERN(sub_8282B0B0);

namespace {
bool TextureMissing(PPCContext& ctx, uint8_t* base, u32 lookup_arg_offset) {
  const PPCContext saved = ctx;
  const u32 material = REX_LOAD_U32(saved.r3.u32 + 16);
  const u32 count = material != 0 ? REX_LOAD_U16(material + 10) : 0;
  bool missing = material == 0;
  for (u32 i = 0; i < count && !missing; ++i) {
    const u32 record = material + 32 + i * 24;
    u32 texture;
    if (REX_LOAD_U16(record + 10) & 0x4000) {
      texture = REX_LOAD_U32(record + 4);
    } else {
      ctx.r3.u64 = record;
      ctx.r4.u64 = REX_LOAD_U32(saved.r3.u32 + lookup_arg_offset);
      sub_8282B0B0(ctx, base);
      texture = ctx.r3.u32;
      ctx = saved;
    }
    missing = texture == 0;
  }
  if (missing) {
    static std::atomic<u32> skipped{0};
    const u32 n = ++skipped;
    if (n <= 5 || n % 1000 == 0) {
      REXLOG_WARN("Draw skipped: a texture of material {:08X} is not loaded ({} so far)", material, n);
    }
    ctx.r3.u64 = 0;  // what both functions return
  }
  return missing;
}
}  // namespace

REX_EXTERN(__imp__sub_8283D7B0);
REX_HOOK_RAW(sub_8283D7B0) {
  if (!TextureMissing(ctx, base, 44)) __imp__sub_8283D7B0(ctx, base);
}

REX_EXTERN(__imp__sub_8283D4F0);
REX_HOOK_RAW(sub_8283D4F0) {
  if (!TextureMissing(ctx, base, 28)) __imp__sub_8283D4F0(ctx, base);
}

// Thread names (as in the Storm 3 port). The game names threads from outside (the SetThreadName
// exception through the RaiseException wrapper sub_8290E7C8). In the runtime a new thread stores
// its own first name before it enters guest code; when both happen at the same moment, the same
// string is freed twice and the app aborts (seen in other ports). Names only serve debuggers, so one
// that arrives before the thread has reached its XAPI entry (sub_8290E8D0) is dropped.
namespace {
std::mutex g_thread_lock;
std::unordered_set<u32> g_started_threads;
}  // namespace

REX_EXTERN(__imp__sub_8290E8D0);
REX_HOOK_RAW(sub_8290E8D0) {
  const u32 thread = REX_LOAD_U32(ctx.r13.u32 + 256);
  {
    std::lock_guard guard(g_thread_lock);
    g_started_threads.insert(REX_LOAD_U32(thread + 332));
  }
  __imp__sub_8290E8D0(ctx, base);
}

REX_EXTERN(__imp__sub_8290E7C8);
REX_HOOK_RAW(sub_8290E7C8) {
  constexpr u32 kSetThreadName = 0x406D1388;
  if (ctx.r3.u32 == kSetThreadName && ctx.r5.u32 == 4 && ctx.r6.u32 != 0 &&
      REX_LOAD_U32(ctx.r6.u32) == 0x1000) {
    const u32 target = REX_LOAD_U32(ctx.r6.u32 + 8);
    if (target != ~u32{0}) {
      std::lock_guard guard(g_thread_lock);
      if (!g_started_threads.contains(target)) {
        return;
      }
    }
  }
  __imp__sub_8290E7C8(ctx, base);
}

// Thread numbers begin again when the game is started a second time in one process (Xenith).
void nunsr::ResetGameFixes() {
  std::lock_guard guard(g_thread_lock);
  g_started_threads.clear();
}
