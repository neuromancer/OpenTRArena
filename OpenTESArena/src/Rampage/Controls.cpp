#include "Controls.h"
#include "Actors.h"

#ifdef RAMPAGE_LAUNCHER
#include <sdl2-re/launcher.h>
#include "GameData.h"
#endif

const sdl2re::Bindings &Rampage::defaultControls()
{
    static const sdl2re::Bindings defaults({
        {SDLK_w, "forward", "Walk forward", {{"scan-W"}, {"up"}}},
        {SDLK_s, "backward", "Walk backward", {{"scan-S"}, {"down"}}},
        {SDLK_a, "strafe-left", "Strafe left", {{"scan-A"}}},
        {SDLK_d, "strafe-right", "Strafe right", {{"scan-D"}}},
        {SDLK_LEFT, "turn-left", "Turn left", {{"left"}}},
        {SDLK_RIGHT, "turn-right", "Turn right", {{"right"}}},
        {SDLK_LSHIFT, "run", "Run", {{"left-shift"}}},
        {SDLK_e, "use", "Open door", {{"e"}, {"space"}}},
        {SDLK_LCTRL, "fire", "Fire", {{"ctrl"}}},
        {UseOrFire, "use-or-fire", "Open nearby door or fire", {{"mouse-left"}}},
        {SDLK_f, "fire-mode", "Switch firing mode", {{"f"}}},
        {SDLK_EQUALS, "increase", "Increase ammunition type or power", {{"scan-="}, {"keypad-plus"}, {"+"}}},
        {SDLK_MINUS, "decrease", "Decrease ammunition type or power", {{"scan--"}, {"keypad-minus"}}},
        {SDLK_F1, "weapon-1", Weapons[0].name, {{"f1"}}},
        {SDLK_F2, "weapon-2", Weapons[1].name, {{"f2"}}},
        {SDLK_F3, "weapon-3", Weapons[2].name, {{"f3"}}},
        {SDLK_F4, "weapon-4", Weapons[3].name, {{"f4"}}},
        {SDLK_F5, "weapon-5", Weapons[4].name, {{"f5"}}},
        {SDLK_F6, "weapon-6", Weapons[5].name, {{"f6"}}},
        {SDLK_F7, "weapon-7", Weapons[6].name, {{"f7"}}},
        {SDLK_F8, "weapon-8", Weapons[7].name, {{"f8"}}},
        {SDLK_m, "map", "Map", {{"m"}}},
        {SDLK_t, "identify", "Target identification", {{"t"}}},
        {SDLK_i, "crosshair", "Crosshair", {{"i"}}},
        {SDLK_h, "objective", "Objective arrow", {{"h"}}},
        {SDLK_v, "schematic", "V-Tec schematic", {{"v"}}},
        {SDLK_TAB, "setup", "Open Setup", {{"tab"}}},
    }, {{"strafe", "Strafe"}, {"walk", "Walk"}, {"turn", "Turn"}, {"look", "Look up and down"}}, {
        {"left-stick-x", "strafe"}, {"left-stick-y", "-walk"}, {"right-stick-x", "turn"}, {"right-stick-y", "look"},
        {"a", "use"}, {"b", "run"}, {"x", "use-or-fire"}, {"y", "map"}, {"right-trigger", "fire"},
        {"start", "setup"}, {"button-1", "fire"}, {"button-2", "use"}, {"button-3", "run"},
        {"axis-1", "turn"}, {"axis-2", "-walk"},
    });
    return defaults;
}

#ifdef RAMPAGE_LAUNCHER
static bool openSettings(sdl2re::Bindings &bindings, const std::filesystem::path &file,
                         std::filesystem::path &data, bool &modern, bool &fullscreen)
{
    std::vector<sdl2re::LaunchFlag> flags{{"fullscreen", "Fullscreen"}};
#ifdef HAVE_VULKAN
    flags.push_back({"modern", "Widescreen Vulkan and mouselook"});
#endif
    if (!data.empty()) bindings.directory = data;
    if (modern) bindings.flags["modern"] = true;
    if (fullscreen) bindings.flags["fullscreen"] = true;
    if (!sdl2re::runLauncher("The Terminator: Rampage", bindings, file, flags,
        [](const auto &directory) { (void)Rampage::findGameData(directory); })) return false;
    data = bindings.directory;
#ifdef HAVE_VULKAN
    modern = bindings.flags["modern"];
#endif
    fullscreen = bindings.flags["fullscreen"];
    return true;
}
Rampage::SettingsLauncher *const Rampage::launchSettings = openSettings;
#else
Rampage::SettingsLauncher *const Rampage::launchSettings = nullptr;
#endif
