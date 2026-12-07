#pragma once

#include <sdl2-re/bindings.h>

namespace Rampage
{
    // Commands accepted by the existing game input handlers. The contextual
    // trigger opens a nearby door before trying to fire.
    constexpr int UseOrFire = -1;
    enum ControlAxis { StrafeAxis, WalkAxis, TurnAxis, LookAxis };
    const sdl2re::Bindings &defaultControls();
    using SettingsLauncher = bool(sdl2re::Bindings &bindings, const std::filesystem::path &file,
                                  std::filesystem::path &data, bool &modern, bool &fullscreen);
    extern SettingsLauncher *const launchSettings;
}
