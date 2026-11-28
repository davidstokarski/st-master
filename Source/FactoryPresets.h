#pragma once
#include <st_shell/st_shell.h>

namespace stmaster
{
/** Registers ST Master's factory presets (masters by style, bus work, delivery). With Global Lock on (the default)
    loading one changes only the sound controls (Balance, Smooth, Release, links); see getGlobalLockParameters(). */
void registerFactoryPresets (st::PresetManager&);
}
