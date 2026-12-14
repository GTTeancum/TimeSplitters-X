// Native replacements for a third batch of the game's hot routines (Xbox
// only): see ts_native_game.cpp.
#pragma once

#if defined(PLATFORM_XBOX)
#include <cstdint>
class PS2Runtime;
struct R5900Context;

// Enter with the first sample's arguments. False unwinds at the
// original call site when a dispatch checkpoint interrupts a bone.
bool tsSampleBone(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, bool blend);

// Registers the native versions (and, with TS_NATIVE_MATH_SELFTEST, tests
// them against the originals first; the outcome is added to g_tsNativeMath).
// Called by applyTimeSplittersOverrides after registerTsNativeFp.
void registerTsNativeGame(PS2Runtime &runtime);
#endif
