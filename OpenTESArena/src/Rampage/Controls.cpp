#include "Controls.h"
#include "Actors.h"

#ifdef RAMPAGE_LAUNCHER
#include <vector>
#include <sdl2-re/launcher.h>
#include "../Assets/IMGFile.h"
#include "../Math/Rect.h"
#include "GameData.h"
#include "Scene.h"
#include "components/archives/bsaarchive.hpp"
#include "components/vfs/manager.hpp"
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
static std::vector<sdl2re::LauncherInstallation> findInstallations(const std::filesystem::path &directory)
{
    std::vector<sdl2re::LauncherInstallation> installations;
    for (const auto &data : Rampage::discoverGameData(directory))
        installations.push_back({data.directory, data.edition == Rampage::Edition::Demo ? "DOS demo" : "CD-ROM"});
    return installations;
}

static sdl2re::LauncherArtwork loadTitleArtwork(const std::filesystem::path &directory)
{
    const auto data = Rampage::findGameData(directory);
    Archives::BsaArchive archive;
    archive.load(VFS::findDosFile(data.directory / "GLOBAL.BSA"));
    const auto entry = archive.open("MAINMENU.MNU");
    IMGFile menu;
    if (!entry || !menu.init("MAINMENU.MNU", *entry) || menu.getWidth() != Rampage::ScreenWidth ||
        menu.getHeight() != Rampage::ScreenHeight || !menu.getPalette()) return {};

    // Both editions use these two rectangles for the lettering in MAINMENU.MNU.
    constexpr Rect terminator{1, 0, 202, 18}, rampage{225, 0, 95, 47};
    constexpr int height = rampage.height;
    constexpr int terminatorWidth = (terminator.width * height + terminator.height / 2) / terminator.height;
    constexpr int width = terminatorWidth + rampage.width;
    sdl2re::LauncherArtwork art{width, height, std::vector<SDL_Color>(width * height)};
    const auto &palette = *menu.getPalette();
    const auto copyWordmark = [&](const Rect &source, int left, int destWidth) {
        // Sample the nearest source pixel at each destination pixel's center.
        for (int y = 0; y < height; ++y) {
            const int sourceY = source.y + (y * source.height + source.height / 2) / height;
            const auto *row = menu.getPixels() + sourceY * menu.getWidth() + source.x;
            auto *dest = art.pixels.data() + y * width + left;
            for (int x = 0; x < destWidth; ++x) {
                const int sourceX = (x * source.width + source.width / 2) / destWidth;
                const auto &color = palette[row[sourceX]];
                dest[x] = {color.r, color.g, color.b, 255};
            }
        }
    };
    copyWordmark(terminator, 0, terminatorWidth);
    copyWordmark(rampage, terminatorWidth, rampage.width);
    return art;
}

static bool openSettings(sdl2re::Bindings &bindings, const std::filesystem::path &file,
                         std::filesystem::path &data, bool &modern, bool &fullscreen)
{
    std::vector<sdl2re::LaunchFlag> flags{{"fullscreen", "Fullscreen"}};
#ifdef HAVE_VULKAN
    flags.push_back({"modern", "Modern mode", true});
#endif
    if (!data.empty()) bindings.directory = data;
    if (modern) bindings.flags["modern"] = true;
    if (fullscreen) bindings.flags["fullscreen"] = true;
    constexpr sdl2re::LauncherSoundDevice soundDevices[] = {{"digital", "Digital"}, {"off", "Off"}};
    if (!sdl2re::runLauncher("The Terminator: Rampage", bindings, file, flags,
        [](const auto &directory) { (void)Rampage::findGameData(directory); }, loadTitleArtwork, findInstallations, soundDevices)) return false;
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
