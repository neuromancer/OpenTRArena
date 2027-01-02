#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <thread>

#include <png.h>
#include <sdl2-re/mt32.h>
#include "SDL.h"
#include "Cinematic.h"
#include "Controls.h"
#include "GameData.h"
#include "GameplayHud.h"
#include "LevelRenderer.h"
#include "MacWindow.h"
#include "MenuArt.h"
#include "Music.h"
#include "SaveMenu.h"
#include "Screenshot.h"
#include "../Assets/VOCFile.h"
#include "../Audio/AudioManager.h"
#include "../Game/Options.h"
#include "../Math/MathUtils.h"
#include "../Math/Rect.h"
#include "../Rendering/RenderBackendType.h"
#include "../Rendering/RenderCamera.h"
#include "../Rendering/RenderDrawCommand.h"
#include "../Rendering/Renderer.h"
#include "../Rendering/RendererUtils.h"
#include "../UI/FontDefinition.h"
#include "../UI/Surface.h"
#include "../UI/UiDrawCommand.h"
#include "../Utilities/Platform.h"
#include "components/vfs/manager.hpp"

namespace
{
    using namespace Rampage;
    namespace fs = std::filesystem;
#ifdef HAVE_VULKAN
    constexpr bool ModernModeAvailable = true;
#else
    constexpr bool ModernModeAvailable = false;
#endif

    enum class Screen
    {
        MainMenu,
        Setup,
        Slots,
        Schematic,
        ComponentList,
        Cinematic,
        DemoMessage,
        Victory,
        DefeatFlash,
        Level
    };

    // Setup control records and Miles volume table from the retail executable.
    constexpr int VolumeSteps[] = {13, 25, 38, 51, 64, 76, 89, 102, 114, 120};
    constexpr double DefaultMusicVolume = 89.0 / 127.0, DefaultSoundVolume = 120.0 / 127.0;
    struct VolumeControl
    {
        int toggleY, stepsY;
        double volume;
        bool enabled = true;
        bool available = true;

        double gain() const { return enabled ? volume : 0.0; }

        void load(double gain)
        {
            enabled = gain > 0.0;
            if (enabled)
            {
                volume = gain;
            }
        }

        bool click(Int2 point)
        {
            if (!available) return false;
            if (Rect(11, toggleY - 2, 67, 9).contains(point))
            {
                enabled = !enabled;
                return true;
            }
            for (int i = 0; i < std::size(VolumeSteps); ++i)
            {
                if (Rect(85 + 12 * i, stepsY - 1, 8, 7).contains(point))
                {
                    volume = VolumeSteps[i] / 127.0;
                    enabled = true;
                    return true;
                }
            }
            return false;
        }

        void draw(Span2D<uint32_t> pixels) const
        {
            const auto light = [&](int x, int y) {
                for (int dy = 0; dy < 5; ++dy)
                {
                    for (int dx = 0; dx < 6; ++dx)
                    {
                        const uint8_t blue = Color::fromRGBA(pixels.get(x + dx, y + dy)).b;
                        pixels.set(x + dx, y + dy, Color(blue, blue, 255).toRGBA());
                    }
                }
            };
            if (available && enabled)
            {
                light(13, toggleY);
                const int volumeStep = MathUtils::roundToInt(127.0 * volume);
                for (int i = 0; i < std::size(VolumeSteps) && VolumeSteps[i] <= volumeStep; ++i)
                {
                    light(86 + 12 * i, stepsY);
                }
            }
        }
    };

    enum MainAction
    {
        NewGame,
        Load,
        Settings,
        Exit,
        Easy,
        Normal,
        Hard
    };
    struct MenuButton
    {
        Rect bounds;
        SDL_Keycode key;
    };
    // The seven 100-byte main-menu control records start at retail module offset 0x15050.
    constexpr MenuButton MainButtons[] = {{{5, 40, 94, 16}, SDLK_n},   {{5, 65, 94, 16}, SDLK_l},
                                          {{5, 90, 94, 16}, SDLK_s},   {{221, 178, 94, 16}, SDLK_ESCAPE},
                                          {{255, 97, 61, 20}, SDLK_e}, {{255, 117, 61, 20}, SDLK_o},
                                          {{255, 137, 61, 20}, SDLK_h}};
    constexpr char AccessCardRequired[] = "ACCESS CARD REQUIRED";

    struct Game : GameSession
    {
        const Edition edition;
        AudioManager audio;
        VolumeControl music{159, 179, DefaultMusicVolume}, sound{169, 190, DefaultSoundVolume};
        int volumeRevision = 0;
        Palette menuColors;
        Frame menu = loadMenu("MAINMENU.MNU", &menuColors);
        Frame setup = loadMenu("SETUP.MNU");
        Frame slots = edition == Edition::Retail ? loadMenu("LOADSAVE.MNU") : Frame{};
        Frame panel; // Schematic, cinematic frame, or final score screen.
        FontDefinition menuFont;
        std::optional<Cinematic> cinematic;
        unsigned completedCinematicFrames = 0;
        SaveMenu saveMenu;
        const bool unlockCheatsAtLaunch;
        uint64_t levelGeneration = 0;
        Screen screen = Screen::MainMenu, returnFromSetup = Screen::MainMenu, returnFromSlots = Screen::MainMenu;
        Screen returnFromDemoMessage = Screen::MainMenu;
        double demoMessageSeconds = 0.0;
        bool running = true, freeLook = false;
        bool showCrosshair = false, showObjectiveHint = true;
        std::optional<int> startFloor;
        std::string message;

        explicit Game(const fs::path &saves, bool unlockCheats = false, Edition edition = Edition::Retail)
            : edition(edition), saveMenu(saves), unlockCheatsAtLaunch(unlockCheats)
        {
            if (!menuFont.init("FONT.DAT")) throw std::runtime_error("Cannot load the menu font FONT.DAT");
        }

        void setInterfaceDefaults(bool modern)
        {
            freeLook = modern;
            showCrosshair = modern;
        }

        std::bitset<Weapons.size()> allWeapons() const
        {
            return std::bitset<Weapons.size()>(edition == Edition::Demo ? 0x13 : 0xFF); // Demo F1, F2 and F5.
        }

        void showDemoMessage(std::string_view text, int color, double seconds)
        {
            drawMenuMessage(panel, menuColors, menuFont, text, color);
            returnFromDemoMessage = screen;
            screen = Screen::DemoMessage;
            demoMessageSeconds = seconds;
        }

        void startLevelMusic()
        {
            audio.stopMusic();
            audio.playMusic(explorationMusic(level->number), true);
            setCombatMusic(audio.getCurrentMusic(), level->actors.combatMusic);
        }

        void enableCheats()
        {
            level->actors.stats.cheats.enabled = true;
            hud.showCheatNotice("CHEATS ENABLED (CTRL+1-5)");
        }

        void enterLevel()
        {
            level->actors.difficulty = difficulty;
            if (unlockCheatsAtLaunch) enableCheats();
            ++levelGeneration;
            screen = Screen::Level;
            message.clear();
            startLevelMusic();
        }

        void showSchematic(bool list)
        {
            panel = makeVtecMenu(level->actors.stats.vtecParts, list, menuFont);
            screen = list ? Screen::ComponentList : Screen::Schematic;
        }

        void finishCinematic()
        {
            const auto sequence = cinematic->sequence;
            const bool played = cinematic->revision > 0;
            completedCinematicFrames += cinematic->revision;
            cinematic.reset();
            switch (sequence)
            {
            case Cinematic::DemoLogo:
                showMainMenu();
                panel.fill(Colors::Black.toRGBA());
                showDemoMessage("\nTHE TERMINATOR: RAMPAGE DEMO VERSION 1.00\n\t\x04" "COPYRIGHT (C) 1993 BETHESDA SOFTWORKS\n"
                               "ALL RIGHTS RESERVED\n\nTHE TERMINATOR (TM) 1984 CINEMA '84.\nA GREENBERG BROTHERS PARTNERSHIP.\n"
                               "ALL RIGHTS RESERVED.\nLICENSED BY HEMDALE FILE CORPORATION.\nTHE TERMINATOR TM DESIGNATES\n"
                               "A TRADEMARK OF CINEMA '84.\nA GREENBERG BROTHERS PARTNERSHIP.\n\n", 14, 10.0);
                break;
            case Cinematic::DemoDefeat: playCinematic(Cinematic::DemoExit); break;
            case Cinematic::DemoExit:
                screen = Screen::MainMenu;
                running = false;
                break;
            case Cinematic::Logos:
                playCinematic(Cinematic::Intro);
                break;
            case Cinematic::Intro:
            case Cinematic::Defeat:
                showMainMenu();
                if (sequence == Cinematic::Defeat) message = "You were killed. Select New Game to restart.";
                break;
            case Cinematic::Briefing:
                newGame();
                break;
            case Cinematic::Ending:
                panel = makeVictoryMenu(*level, menuFont);
                screen = Screen::Victory;
                message = "Meta-Node off-line";
                break;
            case Cinematic::Assembly:
            {
                screen = Screen::Level;
                if (!played) showSchematic(false);
                hud.showNotice({"V-TEC PPC ASSEMBLED", 5});
                startLevelMusic();
                break;
            }
            }
        }

        void nextClip()
        {
            if (!cinematic->next(panel, audio)) finishCinematic();
        }

        void skipCinematic()
        {
            // Each press advances one clip during the victory ending or the demo exit cards.
            if (cinematic->sequence == Cinematic::Ending || cinematic->sequence == Cinematic::DemoExit) nextClip();
            else finishCinematic();
        }

        void playCinematic(Cinematic::Sequence sequence)
        {
            if (edition == Edition::Demo)
            {
                if (sequence == Cinematic::Logos) sequence = Cinematic::DemoLogo;
                if (sequence == Cinematic::Defeat) sequence = Cinematic::DemoDefeat;
            }
            cinematic.emplace(sequence);
            screen = Screen::Cinematic;
            if (sequence != Cinematic::Briefing) audio.stopSounds();
            switch (sequence)
            {
            case Cinematic::DemoLogo:
            case Cinematic::Logos: audio.playMusic("LOGO", false); break;
            case Cinematic::DemoExit: break;
            case Cinematic::DemoDefeat:
            case Cinematic::Intro:
            case Cinematic::Defeat: audio.playMusic("INTRO", true); break;
            case Cinematic::Briefing: break; // The menu click and music continue under the briefing.
            case Cinematic::Ending: audio.playMusic("WIN", false); break;
            case Cinematic::Assembly:
                audio.stopMusic();
                audio.playSoundOneShot("VTECDONE.VOC");
                break;
            }
            nextClip();
        }

        void showMainMenu()
        {
            screen = Screen::MainMenu;
            returnFromSetup = Screen::MainMenu;
            message.clear();
            audio.stopSounds();
            audio.playMusic("INTRO", true);
        }

        void scanFloor()
        {
            if (edition == Edition::Demo || level->actors.stats.vtecParts.all()) return;
            const auto first = level->itemFlats.begin() + static_cast<int>(Pickup::FirstVtecPart);
            const bool found = std::any_of(first, first + VtecPartCount, [](int flat) { return flat >= 0; });
            hud.showNotice({found ? "NEUROSCAN: INDICATES AT LEAST ONE VTEC PART" : "NEUROSCAN: NO VTEC PARTS DETECTED", 5}, 20);
        }

        void openSlots(SaveMenu::Mode mode)
        {
            if (edition == Edition::Demo)
            {
                panel = menuArt();
                showDemoMessage("LOADING AND SAVING HAVE BEEN DISABLED FOR THE DEMO", 4, screen == Screen::MainMenu ? 10.0 : 3.0);
                return;
            }
            if (mode == SaveMenu::Mode::Save && returnFromSetup != Screen::Level)
            {
                message = "Start a game before saving";
                return;
            }
            returnFromSlots = screen;
            saveMenu.open(mode);
            screen = Screen::Slots;
            message.clear();
        }

        void finishSlotAction(SaveMenu::Result result)
        {
            if (result == SaveMenu::Result::Back) back();
            else if (result == SaveMenu::Result::Loaded)
            {
                startFloor.reset();
                audio.stopSounds();
                enterLevel();
            }
        }

        void newGame()
        {
            PlayerStats initial;
            if (level) initial.cheats = level->actors.stats.cheats;
            if (initial.cheats.noDamage) initial.weapons = allWeapons(); // Retail new-game routine 4025.
            if (edition == Edition::Demo)
            {
                // RAMDEMO's player template at DS:2734 and new-game grants at 3c69.
                initial.weapons = allWeapons();
                initial.ammo = {300, 150, 0, 0, 0, 1000};
                initial.vtecParts = VtecParts(0x0810);
            }
            if (startFloor) initial.accessThrough = *startFloor - 1;
            level = loadLevel(edition, startFloor, initial);
            defeatedOnFloor.clear();
            destroyedOnFloor.clear();
            touchingStair = false;
            // Retail heading 0x80 has a positive X and zero Y forward component.
            camera = {level->startX, level->startY, 0.0};
            if (startFloor)
            {
                // Retail 040d scans MAP1 from (50,50) for an empty cell when launched with @N.
                const int start = std::min(50, level->height - 1) * level->width + std::min(50, level->width - 1);
                const auto it = std::find(level->walls.begin() + start, level->walls.end(), 0);
                if (it != level->walls.end())
                {
                    const int cell = static_cast<int>(it - level->walls.begin());
                    camera = {cell % level->width + 0.5, cell / level->width + 0.5, 0.0};
                }
                startFloor.reset();
            }
            hud = {};
            enterLevel();
            // Prime enemy visibility while keeping the first weapon frame on screen.
            updateLevel(ActorSystem::Tick);
            level->actors.weapon.animation.resetTime();
            scanFloor();
        }

        void back()
        {
            audio.playSoundOneShot("CLICK.VOC");
            if (screen == Screen::Slots)
            {
                screen = returnFromSlots;
            }
            else if (screen == Screen::Setup)
            {
                screen = returnFromSetup;
            }
            else if (screen == Screen::Level)
            {
                returnFromSetup = Screen::Level;
                screen = Screen::Setup;
            }
            else
            {
                running = false;
            }
            message.clear();
        }

        void quitToDos()
        {
            if (edition == Edition::Demo) playCinematic(Cinematic::DemoExit);
            else running = false;
        }

        void activate(MainAction action)
        {
            if (edition == Edition::Demo && action >= Easy) return;
            audio.playSoundOneShot("CLICK.VOC");
            switch (action)
            {
            case NewGame:
                if (edition == Edition::Demo) newGame();
                else playCinematic(Cinematic::Briefing);
                break;
            case Load:
                openSlots(SaveMenu::Mode::Load);
                break;
            case Settings:
                returnFromSetup = screen;
                screen = Screen::Setup;
                break;
            case Exit:
                quitToDos();
                break;
            case Easy:
            case Normal:
            case Hard:
                difficulty = action - Easy;
                break;
            }
        }

        void playEncounter(const EncounterEvents &events)
        {
            const auto &gun = level->actors.weapon.info();
            for (const int slot : events.sounds)
            {
                const auto &name = level->sounds[slot];
                if (level->actors.stats.automatic(level->actors.weapon.type) &&
                    (slot == gun.sound || slot == 40) && audio.anyPlayingSounds(level->sounds[gun.sound])) continue;
                audio.playSoundOneShot(name);
            }
            if (events.music >= 0)
            {
                setCombatMusic(audio.getCurrentMusic(), events.music);
            }
        }

        void updateLevel(double dt, bool walking = false, bool triggerHeld = false)
        {
            if (screen != Screen::Level && screen != Screen::DefeatFlash) return;
            hud.hitFlashSeconds = std::max(0.0, hud.hitFlashSeconds - dt);
            if (screen == Screen::DefeatFlash)
            {
                if (hud.hitFlashSeconds == 0.0) playCinematic(Cinematic::Defeat);
                return;
            }
            hud.updateNotices(dt);
            EncounterEvents events;
            const uint64_t before = level->actors.ticks;
            level->update(camera, dt, events, freeLook, triggerHeld);
            if (events.playerHit) hud.hitFlashSeconds = ActorSystem::Tick;
            hud.walking = walking;
            if (walking)
            {
                hud.bobPhase = static_cast<int>((hud.bobPhase + level->actors.ticks - before) % 16);
            }
            const int target = level->actors.aim(*level, camera, freeLook).actor;
            if (target >= 0 && target != hud.target)
            {
                events.sounds.push_back(23);
            }
            hud.target = target;
            playEncounter(events);
            if (level->actors.victoryTicks == 0) playCinematic(Cinematic::Ending);
            else if (level->actors.stats.health == 0)
            {
                if (events.playerHit) screen = Screen::DefeatFlash;
                else playCinematic(Cinematic::Defeat);
            }
        }

        void movePlayer(double forward, double sideways)
        {
            if (level->actors.victoryTicks >= 0) return;
            const int stairs = moveCamera(*level, camera, forward, sideways);
            const bool wasTouching = touchingStair;
            touchingStair = stairs != 0;
            if (stairs != 0)
            {
                if (wasTouching) return;
                if (stairs > 0 && level->requiresAccessCard() && level->actors.stats.accessThrough < level->number)
                {
                    hud.showNotice({AccessCardRequired, 4});
                    return;
                }
                const int destination = level->number + stairs;
                if (destination < 1) return;
                try
                {
                    Level next = loadLevel(edition, destination, level->actors.stats, defeatedOnFloor[destination]);
                    if (const auto it = destroyedOnFloor.find(destination); it != destroyedOnFloor.end())
                        for (const int key : it->second)
                            if (!next.destroyScenery(key)) throw std::runtime_error("Invalid destroyed scenery on destination floor");
                    defeatedOnFloor[level->number] = level->actors.defeated;
                    destroyedOnFloor[level->number] = level->destroyedScenery;
                    next.actors.weapon = level->actors.weapon;
                    next.actors.difficulty = difficulty;
                    level = std::move(next);
                }
                catch (const std::runtime_error &error)
                {
                    std::cerr << "Could not load floor " << destination << ": " << error.what() << "\n";
                    hud.showNotice({"COULD NOT LOAD FLOOR", 4});
                    return;
                }
                ++levelGeneration;
                camera.angle = std::remainder(camera.angle + std::numbers::pi, 2.0 * std::numbers::pi);
                hud.target = -1;
                hud.notice = {};
                hud.hitFlashSeconds = 0.0;
                scanFloor();
                startLevelMusic();
                return;
            }

            const int cell = static_cast<int>(camera.y) * level->width + static_cast<int>(camera.x);
            const int drop = level->actors.dropAt(cell);
            const Pickup item = drop < 0 ? level->pickupAt(cell) : static_cast<Pickup>(level->actors.instances[drop].info().ammoDrop);
            if (item == Pickup::None) return;
            const auto oldParts = level->actors.stats.vtecParts;
            const auto notice = level->actors.takeItem(item, level->number);
            if (notice)
            {
                if (drop >= 0) level->actors.instances[drop].ammoDropCell = -1;
                else level->walls[cell] = 0;
                if (!notice->text.empty()) hud.showNotice(*notice);
                audio.playSoundOneShot(level->sounds[30]);
                if (oldParts != level->actors.stats.vtecParts)
                {
                    if (level->actors.stats.vtecParts.all()) playCinematic(Cinematic::Assembly);
                    else showSchematic(false);
                }
            }
        }

        void fire()
        {
            EncounterEvents events;
            level->actors.fire(*level, camera, freeLook, events);
            playEncounter(events);
        }

        bool useDoor()
        {
            if (const auto slot = openDoor(*level, camera))
            {
                audio.playSoundOneShot(level->sounds[*slot]);
                return true;
            }
            return false;
        }

        void click(Int2 point)
        {
            message.clear();
            if (screen == Screen::MainMenu)
            {
                for (int i = 0; i < std::size(MainButtons); ++i)
                {
                    if (MainButtons[i].bounds.contains(point))
                    {
                        activate(static_cast<MainAction>(i));
                        break;
                    }
                }
            }
            else if (screen == Screen::Setup)
            {
                if (Rect(246, 3, 73, 20).contains(point))
                {
                    back();
                }
                else if (Rect(236, 180, 78, 16).contains(point))
                {
                    quitToDos();
                }
                else if (Rect(2, 3, 72, 20).contains(point))
                {
                    audio.playSoundOneShot("CLICK.VOC");
                    openSlots(SaveMenu::Mode::Load);
                }
                else if (Rect(78, 3, 73, 20).contains(point))
                {
                    openSlots(SaveMenu::Mode::Save);
                }
                else if (Rect(155, 3, 73, 20).contains(point))
                {
                    openSlots(SaveMenu::Mode::Delete);
                }
                else if (music.click(point) || sound.click(point))
                {
                    ++volumeRevision;
                    audio.setMusicVolume(music.gain());
                    audio.setSoundVolume(sound.gain());
                    audio.playSoundOneShot("CLICK.VOC");
                }
            }
            else if (screen == Screen::Slots)
            {
                finishSlotAction(saveMenu.click(point, *this));
            }
            else if (screen == Screen::DemoMessage) screen = returnFromDemoMessage;
            else if (screen == Screen::Cinematic) skipCinematic();
            else if (screen == Screen::Victory) showMainMenu();
            else if (screen == Screen::ComponentList) showSchematic(false);
            else if (screen == Screen::Schematic)
            {
                if (Rect(234, 20, 79, 16).contains(point)) screen = Screen::Level;
                else if (Rect(186, 44, 131, 16).contains(point)) showSchematic(true);
            }
        }

        void key(SDL_Keycode k)
        {
            if (screen == Screen::MainMenu)
            {
                if (k == SDLK_RETURN)
                {
                    activate(NewGame);
                    return;
                }
                for (int i = 0; i < std::size(MainButtons); ++i)
                {
                    if (k == MainButtons[i].key)
                    {
                        activate(static_cast<MainAction>(i));
                        break;
                    }
                }
            }
            else if (screen == Screen::Slots)
            {
                finishSlotAction(saveMenu.key(k, *this));
            }
            else if (screen == Screen::DemoMessage) screen = returnFromDemoMessage;
            else if (screen == Screen::Cinematic) skipCinematic();
            else if (screen == Screen::Victory) showMainMenu();
            else if (screen == Screen::ComponentList) showSchematic(false);
            else if (screen == Screen::Schematic)
            {
                if (k == SDLK_F1) showSchematic(true);
                else if (k == SDLK_ESCAPE || k == SDLK_RETURN || k == SDLK_v) screen = Screen::Level;
            }
            else if (k == SDLK_ESCAPE && (screen == Screen::Level || screen == Screen::Setup))
            {
                back();
            }
            else if (screen == Screen::Level && k == SDLK_TAB)
            {
                back();
            }
            else if (screen == Screen::Level && (k == SDLK_e || k == SDLK_SPACE))
            {
                useDoor();
            }
            else if (screen == Screen::Level && k == SDLK_m)
            {
                hud.showMap = !hud.showMap;
            }
            else if (screen == Screen::Level && k == SDLK_t)
            {
                hud.showTarget = !hud.showTarget;
            }
            else if (screen == Screen::Level && k == SDLK_i)
            {
                showCrosshair = !showCrosshair;
            }
            else if (screen == Screen::Level && k == SDLK_h)
            {
                showObjectiveHint = !showObjectiveHint;
            }
            else if (screen == Screen::Level && k >= SDLK_F1 && k <= SDLK_F8)
            {
                auto &actors = level->actors;
                if (k == SDLK_F8 && actors.stats.vtecParts.all()) actors.stats.weapons.set(static_cast<size_t>(WeaponType::Vtec));
                actors.selectWeapon(static_cast<WeaponType>(k - SDLK_F1));
            }
            else if (screen == Screen::Level && (k == SDLK_EQUALS || k == SDLK_PLUS || k == SDLK_MINUS ||
                                                 k == SDLK_KP_PLUS || k == SDLK_KP_MINUS))
            {
                auto &actors = level->actors;
                const int step = (k == SDLK_MINUS || k == SDLK_KP_MINUS) ? -1 : 1;
                if (actors.weapon.type == WeaponType::M30) actors.stats.grenade = std::clamp(actors.stats.grenade + step, 0, 2);
                if (actors.weapon.type == WeaponType::Vtec) actors.stats.watts = std::clamp(actors.stats.watts + 50 * step, 50, 200);
            }
            else if (screen == Screen::Level && k == SDLK_f)
            {
                auto &actors = level->actors;
                const auto type = actors.weapon.type;
                if (type == WeaponType::M16 || type == WeaponType::AK47 || type == WeaponType::Vtec)
                    actors.stats.singleFire.flip(static_cast<size_t>(type));
            }
            else if (screen == Screen::Level && k == SDLK_v) showSchematic(false);
            else if (screen == Screen::Setup)
            {
                if (k == SDLK_RETURN) back();
                else if (k == SDLK_l) openSlots(SaveMenu::Mode::Load);
                else if (k == SDLK_s) openSlots(SaveMenu::Mode::Save);
                else if (k == SDLK_d) openSlots(SaveMenu::Mode::Delete);
            }
        }

        const Frame &menuArt() const
        {
            switch (screen)
            {
            case Screen::MainMenu:
                return menu;
            case Screen::Setup:
                return setup;
            case Screen::Slots:
                return slots;
            case Screen::Schematic:
            case Screen::ComponentList:
            case Screen::Cinematic:
            case Screen::DemoMessage:
            case Screen::Victory:
                return panel;
            case Screen::DefeatFlash:
            case Screen::Level:
                break;
            }
            throw std::logic_error("No menu artwork for this screen");
        }

        unsigned menuRevision() const
        {
            switch (screen)
            {
            case Screen::MainMenu: return difficulty;
            case Screen::Setup: return volumeRevision;
            case Screen::Slots: return saveMenu.revision;
            case Screen::Cinematic: return completedCinematicFrames + cinematic->revision;
            case Screen::Schematic:
            case Screen::ComponentList: return static_cast<unsigned>(level->actors.stats.vtecParts.to_ulong());
            default: return 0;
            }
        }

        std::string title() const
        {
            const std::string base = "The Terminator: Rampage";
            if (!message.empty())
            {
                return base + " - " + message;
            }
            if (screen != Screen::Level) return base;
            const auto &actors = level->actors;
            return base + " - " + level->name + " | Health " + std::to_string(actors.stats.health) + " | " +
                   actors.weapon.info().name + " " + std::to_string(actors.stats.ammo[actors.stats.ammoType(actors.weapon.type)]);
        }
    };

    struct Display
    {
        Window window;
        Renderer renderer;
        ScopedUiTextureRef menuTexture;
        std::optional<ScopedUiTextureRef> screenshotLabel;
        std::string screenshotTitle;
        std::chrono::steady_clock::time_point screenshotNoticeUntil{};
        std::unique_ptr<LevelRenderer> scene;
        std::unique_ptr<GameplayHud> hud;
        uint64_t levelGeneration = 0;
        std::optional<Screen> uploadedMenu;
        unsigned uploadedRevision = 0;
        Options options;
        bool modernInterface;
        Double2 mouseRadiansPerCount;
        double pitchLimitRadians;

        Display(std::optional<bool> modern, bool checking, RenderWindowMode windowMode = RenderWindowMode::Window)
        {
            const fs::path root = Platform::getBasePath();
            const bool defaultModern = modern.value_or(ModernModeAvailable);
            const auto defaultBackend = defaultModern ? RenderBackendType::Vulkan : RenderBackendType::Sdl2DSoft3D;
            const int presentedHeight = MathUtils::roundToInt(ScreenHeight * RendererUtils::getTallPixelRatio(!defaultModern));
            options.setGraphics_ScreenWidth(3 * ScreenWidth);
            options.setGraphics_ScreenHeight(3 * presentedHeight);
            options.setGraphics_GraphicsAPI(static_cast<int>(defaultBackend));
            options.setGraphics_ModernInterface(defaultModern);
            options.setGraphics_ResolutionScale(1.0);
            options.setGraphics_RenderThreadsMode(1);
            options.setGraphics_VerticalFOV(MathUtils::radToDeg(2.0 * std::atan(0.5)));
            options.setAudio_MusicVolume(DefaultMusicVolume);
            options.setAudio_SoundVolume(DefaultSoundVolume);
            options.setInput_HorizontalSensitivity(2.5);
            options.setInput_VerticalSensitivity(2.5);
            options.setInput_InvertVerticalAxis(false);
            options.setInput_CameraPitchLimit(85.0);
            options.useCurrentSettingsAsDefaults();
            options.setChangesDirectory((root / "options").string() + "/");
            if (!checking && fs::exists(root / "options" / Options::CHANGES_FILENAME))
            {
                options.loadChanges();
            }
            modernInterface = modern.value_or(options.getGraphics_ModernInterface());
            const auto backend = modern.has_value() ? defaultBackend :
                static_cast<RenderBackendType>(options.getGraphics_GraphicsAPI());
            const bool vulkan = backend == RenderBackendType::Vulkan;
            if (vulkan && !ModernModeAvailable)
            {
                throw std::runtime_error("Modern Vulkan rendering needs Vulkan development files at CMake configure "
                                         "time. Install them and rebuild.");
            }
            // Exercise the classic side bars in the same 16:10 window shape as the modern rendering check.
            const int w = checking ? presentedHeight * ScreenWidth / ScreenHeight : options.getGraphics_ScreenWidth();
            const int h = checking ? presentedHeight : options.getGraphics_ScreenHeight();
            const uint32_t flags = SDL_WINDOW_RESIZABLE | (vulkan ? SDL_WINDOW_VULKAN : 0);
            const int letterboxMode = modernInterface ? 0 : 1; // Upstream 16:10 and 4:3 UI layouts.
            if (!window.init(w, h, windowMode, flags, letterboxMode, true))
            {
                throw std::runtime_error(std::string("Could not open the game window: ") + SDL_GetError());
            }
            window.setTitle("The Terminator: Rampage");
            updateDisplaySettings();
            pitchLimitRadians = MathUtils::degToRad(options.getInput_CameraPitchLimit());
            if (!modernInterface) window.fixedSceneResolution = Int2(ScreenWidth, ScreenHeight);
            const auto resolution = [this]() { return modernInterface ? options.getGraphics_ResolutionScale() : 1.0; };
            fs::path data = root / "data";
            if (vulkan && !fs::exists(data / "shaders/Basic.spv"))
            {
                data = root / "../data";
            }
            const std::string assets = data.string() + "/";
            if (!renderer.init(&window, backend, resolution, options.getGraphics_RenderThreadsMode(),
                               DitheringMode::None, false, assets))
            {
                throw std::runtime_error(
                    vulkan
                        ? "Could not initialize the engine's Vulkan backend. Check the Vulkan driver and data/shaders."
                        : "Could not initialize the engine's software backend.");
            }
            const int menuID = renderer.createUiTexture(ScreenWidth, ScreenHeight);
            if (menuID < 0)
            {
                throw std::runtime_error("Could not allocate the retail menu texture");
            }
            menuTexture.init(menuID, renderer);
        }

        void toggleFullscreen()
        {
            const bool fullscreen = (SDL_GetWindowFlags(window.window) & SDL_WINDOW_FULLSCREEN) != 0;
            window.setMode(fullscreen ? RenderWindowMode::Window : RenderWindowMode::BorderlessFullscreen);
        }

        void draw(Game &game, const ScopedUiTextureRef *notice = nullptr)
        {
            RenderElement2D noticeElement;
            const auto makeUi = [&](Span<const RenderElement2D> elements) {
                UiDrawCommandList ui;
                ui.addElements(elements);
                if (notice)
                {
                    const Int2 size = notice->getDimensions();
                    const Rect bounds((ScreenWidth - size.x) / 2, 16, size.x, size.y);
                    noticeElement = RenderElement2D(notice->get(), window.originalToNative(bounds), window.getLetterboxRect());
                    ui.addElements({&noticeElement, 1});
                }
                return ui;
            };
            if (game.screen == Screen::Level || game.screen == Screen::DefeatFlash)
            {
                if (!scene || levelGeneration != game.levelGeneration)
                {
                    scene = std::make_unique<LevelRenderer>(renderer, *game.level, options.getGraphics_RenderThreadsMode());
                    hud = std::make_unique<GameplayHud>(renderer, *game.level, modernInterface);
                    levelGeneration = game.levelGeneration;
                }
                const Camera &c = game.camera;
                // In classic mode the 320x200 view gains its 1.2x pixel height when presented, just like the HUD.
                const RenderCamera camera = c.toRenderCamera(options.getGraphics_VerticalFOV(), window.getSceneViewAspectRatio());
                const bool showCrosshair = game.showCrosshair && game.screen == Screen::Level;
                const auto elements = hud->draw(*game.level, c, game.hud, window, showCrosshair, game.showObjectiveHint);
                scene->draw(*game.level, camera, makeUi(elements));
                return;
            }

            if (uploadedMenu != game.screen || uploadedRevision != game.menuRevision())
            {
                auto texture = menuTexture.lockTexels();
                if (!texture.isValid())
                {
                    throw std::runtime_error("Could not upload the retail menu");
                }
                auto pixels = texture.getTexels32();
                const Frame &art = game.menuArt();
                std::copy(art.begin(), art.end(), pixels.begin());
                if (game.screen == Screen::MainMenu && game.edition == Edition::Retail)
                {
                    const Rect &r = MainButtons[Easy + game.difficulty].bounds;
                    const uint32_t color = Color(89, 107, 161).toRGBA();
                    for (int x = r.x; x < r.getRight(); ++x)
                    {
                        pixels.set(x, r.y, color);
                        pixels.set(x, r.getBottom() - 1, color);
                    }
                    for (int y = r.y; y < r.getBottom(); ++y)
                    {
                        pixels.set(r.x, y, color);
                        pixels.set(r.getRight() - 1, y, color);
                    }
                }
                else if (game.screen == Screen::Setup)
                {
                    game.music.draw(pixels);
                    game.sound.draw(pixels);
                }
                else if (game.screen == Screen::Slots) game.saveMenu.draw(pixels, game.menuFont);
                menuTexture.unlockTexels();
                uploadedMenu = game.screen;
                uploadedRevision = game.menuRevision();
            }
            RenderElement2D element(menuTexture.get(), window.getLetterboxRect());
            RenderFrameSettings settings;
            settings.clearColor = Colors::Black;
            renderer.submitFrame(RenderDrawCommandList(), makeUi({&element, 1}), RenderCamera(), settings);
        }

        void updateDisplaySettings()
        {
#if defined(__MACOSX__) && defined(HAVE_VULKAN)
            window.preferImmediatePresent = preferImmediateWindowPresentation(window.window);
#endif
            // Use the borderless fullscreen dimensions so resizing a window doesn't change the turn per count.
            SDL_Rect bounds{};
            const int monitor = SDL_GetWindowDisplayIndex(window.window);
            if (monitor < 0 || SDL_GetDisplayBounds(monitor, &bounds) != 0 || bounds.w <= 0 || bounds.h <= 0)
            {
                bounds.w = options.getGraphics_ScreenWidth();
                bounds.h = options.getGraphics_ScreenHeight();
            }
            const double scale = MathUtils::degToRad(100.0) / std::min(bounds.w, bounds.h);
            mouseRadiansPerCount.x = scale * options.getInput_HorizontalSensitivity();
            mouseRadiansPerCount.y = scale * options.getInput_VerticalSensitivity() *
                                     (options.getInput_InvertVerticalAxis() ? 1 : -1);
        }

        void mouseLook(Camera &camera, Double2 delta) const
        {
            turnCamera(camera, delta.x * mouseRadiansPerCount.x, delta.y * mouseRadiansPerCount.y, pitchLimitRadians);
        }

        Surface capture(Game &game)
        {
            // A second capture during the confirmation should still contain the clean game frame.
            draw(game);
            return renderer.getScreenshot();
        }

        fs::path takeScreenshot(Game &game, const fs::path &directory = {})
        {
            fs::path file;
            std::string message;
            try
            {
                file = saveScreenshot(capture(game), directory);
                message = "Saved " + file.filename().string();
                const auto utf8 = file.u8string();
                screenshotTitle = "Screenshot saved to " + std::string(utf8.begin(), utf8.end());
                std::cout << screenshotTitle << '\n';
            }
            catch (const std::exception &error)
            {
                message = "Screenshot failed";
                screenshotTitle = message + ": " + error.what();
                std::cerr << screenshotTitle << '\n';
            }
            screenshotLabel.emplace(makeHudLabel(renderer, message, Colors::White));
            screenshotNoticeUntil = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            return file;
        }

        void present(Game &game, std::chrono::steady_clock::time_point now)
        {
            const bool showNotice = screenshotLabel && now < screenshotNoticeUntil;
            const std::string title = showNotice ? screenshotTitle : game.title();
            if (title != SDL_GetWindowTitle(window.window)) window.setTitle(title.c_str());
            if (!(SDL_GetWindowFlags(window.window) & SDL_WINDOW_MINIMIZED))
                draw(game, showNotice ? &*screenshotLabel : nullptr);
        }
    };

    struct GameplayInput
    {
        explicit GameplayInput(const sdl2re::Bindings &bindings = defaultControls()) : controls(bindings) {}
        sdl2re::InputState controls;
        std::bitset<SDL_NUM_SCANCODES> held;
        std::optional<std::chrono::steady_clock::time_point> ctrlPressed;
        bool waiting = false, ctrlFiring = false, mouseFiring = false;

        bool ctrlDown() const { return held[SDL_SCANCODE_LCTRL] || held[SDL_SCANCODE_RCTRL]; }

        void cancelCtrlFire()
        {
            ctrlPressed.reset();
            ctrlFiring = false;
        }

        void mouseButton(Game &game, bool down)
        {
            if (!down)
            {
                mouseFiring = false;
                return;
            }
            if (waiting || mouseFiring) return;
            game.message.clear();
            if (game.useDoor()) return;
            if (!ctrlFiring) game.fire();
            mouseFiring = true;
            if (ctrlPressed)
            {
                ctrlPressed.reset();
                ctrlFiring = true;
            }
        }

        void clear()
        {
            held.reset();
            controls.clear();
            cancelCtrlFire();
            waiting = mouseFiring = false;
        }

        void command(Game &game, int key, bool down)
        {
            if (game.screen != Screen::Level) return;
            if (key == UseOrFire) mouseButton(game, down);
            else if (key == SDLK_LCTRL)
            {
                if (down && mouseFiring) ctrlFiring = true;
                else if (down) ctrlPressed = std::chrono::steady_clock::now();
                else
                {
                    if (ctrlPressed) game.fire();
                    cancelCtrlFire();
                }
            }
            else if (down) game.key(key);
        }

        bool cheatKey(Game &game, SDL_Scancode code, bool down)
        {
            held.set(code, down);
            const bool ctrl = ctrlDown();
            // Retail 0ba9 polls the physical scan codes. After accepting a chord it waits for Ctrl and O to be up.
            if (waiting)
            {
                waiting = ctrl || held[SDL_SCANCODE_O];
                return true;
            }
            auto &stats = game.level->actors.stats;
            auto &cheats = stats.cheats;
            if (!cheats.enabled && held[SDL_SCANCODE_R] && held[SDL_SCANCODE_G] && held[SDL_SCANCODE_K] && held[SDL_SCANCODE_O])
            {
                game.enableCheats();
                cancelCtrlFire();
                waiting = true;
                return true;
            }
            if (ctrl && cheats.enabled)
            {
                const auto toggle = [&](bool &enabled, std::string name) {
                    enabled = !enabled;
                    game.hud.showCheatNotice(name + (enabled ? " ON" : " OFF"));
                };
                if (held[SDL_SCANCODE_1]) toggle(cheats.fullMap, "FULL MAP");
                else if (held[SDL_SCANCODE_2]) toggle(cheats.unlimitedAmmo, "UNLIMITED AMMO");
                else if (held[SDL_SCANCODE_3]) toggle(cheats.noDamage, "INVULNERABILITY");
                else if (held[SDL_SCANCODE_4])
                {
                    stats.weapons = game.allWeapons();
                    game.hud.showCheatNotice("ALL WEAPONS AVAILABLE");
                }
                else if (held[SDL_SCANCODE_5])
                {
                    stats.accessThrough = std::max(stats.accessThrough, game.level->number);
                    game.touchingStair = false;
                    if (game.hud.notice.text == AccessCardRequired) game.hud.notice = {};
                    game.hud.showCheatNotice("FLOOR ACCESS GRANTED");
                }
                else return false;
                cancelCtrlFire();
                waiting = true;
                return true;
            }
            return false;
        }

        void handle(Game &game, SDL_Scancode code, bool down, SDL_Keycode key = SDLK_UNKNOWN, Uint16 modifiers = 0)
        {
            if (code <= SDL_SCANCODE_UNKNOWN || code >= SDL_NUM_SCANCODES) return;
            if (cheatKey(game, code, down))
            {
                controls.clear();
                mouseFiring = false;
                return;
            }
            if (key == SDLK_ESCAPE && down) { game.key(key); return; }
            controls.key({code, key, modifiers, 0}, down, [&](int action, bool pressed) { command(game, action, pressed); });
        }

        bool triggerHeld(Game &game, std::chrono::steady_clock::time_point now)
        {
            if (game.screen != Screen::Level || waiting) return false;
            // Mouse and Ctrl share the retail trigger. A lone Ctrl press also allows time for a shortcut.
            if (ctrlPressed && now - *ctrlPressed >= std::chrono::duration<double>(2 * ActorSystem::Tick))
            {
                game.fire();
                ctrlPressed.reset();
                ctrlFiring = true;
            }
            return ctrlFiring || mouseFiring;
        }
    };

    void play(Game &game, std::optional<bool> modern, RenderWindowMode windowMode, const sdl2re::Bindings &bindings)
    {
        Display display(modern, false, windowMode);
        game.setInterfaceDefaults(display.modernInterface);
        game.music.load(display.options.getAudio_MusicVolume());
        game.sound.load(display.options.getAudio_SoundVolume());
        game.sound.available = bindings.soundDevice != "off";
        game.audio.init(game.music.gain(), game.sound.gain(), 16, 0, false, "", "", game.sound.available);
        game.playCinematic(Cinematic::Logos);
        int savedVolumeRevision = game.volumeRevision;
        bool focused = (SDL_GetWindowFlags(display.window.window) & SDL_WINDOW_INPUT_FOCUS) != 0;
        bool captured = false;
        bool cursorVisible = true;
        GameplayInput input(bindings);
        sdl2re::JoystickReader joystick;
        joystick.use_raw(bindings.source == SDL_PAD_SOURCE_JOYSTICK);
        joystick.start();
        std::array<bool, SDL_PAD_CONTROLS> lastButtons{};
        const auto command = [&](int action, bool down) { input.command(game, action, down); };
        SDL_Scancode screenshotKey = SDL_SCANCODE_UNKNOWN;
        bool enteringText = false;
        SDL_StopTextInput();
        const auto syncMouse = [&]() {
            const bool wanted = display.modernInterface && focused && game.running &&
                                game.screen == Screen::Level;
            if (wanted != captured)
            {
                if (SDL_SetRelativeMouseMode(wanted ? SDL_TRUE : SDL_FALSE) != 0)
                {
                    throw std::runtime_error(std::string("Could not change mouse capture: ") + SDL_GetError());
                }
                captured = wanted;
            }
            const bool showCursor = !focused || (game.screen != Screen::Cinematic && game.screen != Screen::DefeatFlash);
            if (showCursor != cursorVisible)
            {
                SDL_ShowCursor(showCursor ? SDL_ENABLE : SDL_DISABLE);
                cursorVisible = showCursor;
            }
        };
        auto last = std::chrono::steady_clock::now();
        while (game.running)
        {
            const auto frameStart = std::chrono::steady_clock::now();
            Double2 mouseDelta;
            const auto applyMouseLook = [&]() {
                if (mouseDelta.x != 0.0 || mouseDelta.y != 0.0)
                {
                    display.mouseLook(game.camera, mouseDelta);
                    mouseDelta = {};
                }
            };
            SDL_Event e;
            while (SDL_PollEvent(&e))
            {
                if (e.type == SDL_MOUSEMOTION)
                {
                    if (captured && !input.waiting)
                    {
                        // Apply a reversal separately so looking away from the pitch limit responds immediately.
                        if ((mouseDelta.y > 0 && e.motion.yrel < 0) || (mouseDelta.y < 0 && e.motion.yrel > 0))
                            applyMouseLook();
                        mouseDelta.x += e.motion.xrel;
                        mouseDelta.y += e.motion.yrel;
                    }
                    continue;
                }
                // A shot or menu action must see only the mouse motion that preceded it.
                applyMouseLook();
                const bool wasPlaying = game.screen == Screen::Level && focused;
                if (e.type == SDL_QUIT)
                {
                    game.running = false;
                }
                else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP)
                {
                    auto key = e.key.keysym.sym;
                    const bool down = e.type == SDL_KEYDOWN;
                    const auto scan = e.key.keysym.scancode != SDL_SCANCODE_UNKNOWN ? e.key.keysym.scancode : SDL_GetScancodeFromKey(key);
                    if (focused && down && (e.key.keysym.mod & (KMOD_GUI | KMOD_CTRL)) &&
                        (key == SDLK_s || key == SDLK_RETURN || key == SDLK_KP_ENTER))
                    {
                        if (!e.key.repeat)
                        {
                            if (wasPlaying && (e.key.keysym.mod & KMOD_CTRL)) input.cancelCtrlFire();
                            if (key != SDLK_s) display.toggleFullscreen();
                            else if (screenshotKey == SDL_SCANCODE_UNKNOWN)
                            {
                                screenshotKey = scan;
                                display.takeScreenshot(game);
                            }
                        }
                        continue;
                    }
                    if (!down && scan == screenshotKey) screenshotKey = SDL_SCANCODE_UNKNOWN;
                    const bool modifier = key == SDLK_LGUI || key == SDLK_RGUI || key == SDLK_LCTRL || key == SDLK_RCTRL;
                    if (wasPlaying)
                    {
                        if (!e.key.repeat) input.handle(game, scan, down, key, e.key.keysym.mod);
                    }
                    else if (focused && down && !modifier && (!e.key.repeat || (game.screen == Screen::Slots &&
                        (key == SDLK_UP || key == SDLK_DOWN || key == SDLK_BACKSPACE)))) game.key(key);
                }
                else if (e.type == SDL_TEXTINPUT && enteringText)
                {
                    if (screenshotKey == SDL_SCANCODE_UNKNOWN || SDL_strcasecmp(e.text.text, "s") != 0) game.saveMenu.text(e.text.text);
                }
                else if (e.type == SDL_MOUSEWHEEL && wasPlaying && !input.waiting)
                {
                    input.controls.wheel(e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y, command);
                }
                else if (e.type == SDL_MOUSEWHEEL && game.screen == Screen::Slots)
                {
                    game.saveMenu.scroll(e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? e.wheel.y : -e.wheel.y);
                }
                else if (e.type == SDL_RENDER_TARGETS_RESET)
                {
                    display.renderer.handleRenderTargetsReset();
                }
                else if (e.type == SDL_WINDOWEVENT)
                {
                    if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                    {
                        focused = false;
                        screenshotKey = SDL_SCANCODE_UNKNOWN;
                    }
                    else if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
                    {
                        focused = true;
                    }
                    else if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED && e.window.data1 > 0 && e.window.data2 > 0)
                    {
                        display.updateDisplaySettings();
                        display.renderer.resize(e.window.data1, e.window.data2);
                    }
                    else if (e.window.event == SDL_WINDOWEVENT_MOVED) display.updateDisplaySettings();
                }
                else if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP)
                {
                    const bool down = e.type == SDL_MOUSEBUTTONDOWN;
                    const double scale = display.window.getLogicalToPixelScale();
                    const Int2 pixel(static_cast<int>(e.button.x * scale), static_cast<int>(e.button.y * scale));
                    if (game.screen == Screen::Level)
                    {
                        if (focused && !input.waiting && (!down || display.window.getSceneViewRect().contains(pixel)))
                            input.controls.mouse(e.button.button, down, command);
                    }
                    else if (down && e.button.button == SDL_BUTTON_LEFT && display.window.letterboxContains(pixel))
                    {
                        game.click(display.window.nativeToOriginal(pixel));
                    }
                }
                if (!focused || game.screen != Screen::Level) input.clear();
                syncMouse();
                if (!wasPlaying && focused && game.screen == Screen::Level) last = std::chrono::steady_clock::now();
                const bool editing = focused && game.screen == Screen::Slots && game.saveMenu.editing();
                if (editing != enteringText)
                {
                    if (editing) SDL_StartTextInput();
                    else SDL_StopTextInput();
                    enteringText = editing;
                }
            }
            applyMouseLook();
            joystick.update();
            const auto pad = joystick.snapshot(bindings.slot, bindings.source);
            const bool playing = focused && game.screen == Screen::Level;
            input.controls.controller(pad, command, playing && !input.waiting);
            if (playing && game.screen != Screen::Level) input.clear();
            if (!playing && focused && game.screen != Screen::Level)
            {
                const int first = pad.mapped ? 0 : SDL_PAD_STICK_BUTTON;
                if (pad.held[first] && !lastButtons[first]) game.key(SDLK_RETURN);
                else if (pad.held[first + 1] && !lastButtons[first + 1]) game.key(SDLK_ESCAPE);
                else if (pad.mapped && pad.held[12] && !lastButtons[12]) game.key(SDLK_UP);
                else if (pad.mapped && pad.held[13] && !lastButtons[13]) game.key(SDLK_DOWN);
            }
            lastButtons = pad.held;
            if (savedVolumeRevision != game.volumeRevision)
            {
                display.options.setAudio_MusicVolume(game.music.gain());
                display.options.setAudio_SoundVolume(game.sound.gain());
                display.options.saveChanges();
                savedVolumeRevision = game.volumeRevision;
            }
            game.audio.updateSources();
            if (!game.running)
            {
                break;
            }
            const auto now = std::chrono::steady_clock::now();
            const double elapsed = std::chrono::duration<double>(now - last).count();
            const double dt = std::min(elapsed, 0.05);
            last = now;
            if (focused && game.screen == Screen::Cinematic && !game.cinematic->update(std::min(elapsed, 0.25), game.panel, game.audio))
                game.nextClip();
            else if (focused && game.screen == Screen::DemoMessage)
            {
                game.demoMessageSeconds -= elapsed;
                if (game.demoMessageSeconds <= 0.0) game.screen = game.returnFromDemoMessage;
            }
            else if (focused && game.screen == Screen::DefeatFlash) game.updateLevel(elapsed);
            else if (game.screen == Screen::Level && focused && !input.waiting)
            {
                const auto movement = [&](int positive, int negative, ControlAxis axis) {
                    return std::clamp(input.controls.held(positive) - input.controls.held(negative) + input.controls.axis(axis), -1.0f, 1.0f);
                };
                const double turn = movement(SDLK_RIGHT, SDLK_LEFT, TurnAxis) * 2.4 * dt;
                const double pitch = game.freeLook ? -input.controls.axis(LookAxis) * 2.4 * dt : 0.0;
                turnCamera(game.camera, turn, pitch, display.pitchLimitRadians);
                const double forward = movement(SDLK_w, SDLK_s, WalkAxis);
                const double sideways = movement(SDLK_d, SDLK_a, StrafeAxis);
                const double speed = dt * (input.controls.held(SDLK_LSHIFT) ? 4.0 : 2.3) /
                                     std::max(1.0, std::hypot(forward, sideways));
                const Double2 before(game.camera.x, game.camera.y);
                game.movePlayer(forward * speed, sideways * speed);
                const bool walking = before != Double2(game.camera.x, game.camera.y);
                const bool triggerHeld = input.triggerHeld(game, now);
                game.updateLevel(std::min(elapsed, 0.25), walking, triggerHeld);
                if (game.screen != Screen::Level) input.clear();
            }
            syncMouse();
            display.present(game, now);
            std::this_thread::sleep_until(frameStart + std::chrono::milliseconds(8));
        }
    }

    void checkScreenshot(Display &display, Game &game, const Surface &original, const fs::path &directory)
    {
        const auto src = original.getPixels();
        if (!display.modernInterface)
        {
            const Rect canvas = display.window.getLetterboxRect();
            if (canvas.x <= 0 || std::abs(3 * canvas.width - 4 * canvas.height) > 3)
                throw std::runtime_error("Classic picture did not fit the 16:10 test window at 4:3");
            for (int y = 0; y < src.getHeight(); ++y)
                for (int x = 0; x < src.getWidth(); ++x)
                    if (!canvas.contains({x, y}) && src.get(x, y) != Colors::Black.toRGBA())
                        throw std::runtime_error("Classic scene or HUD drew into the display margins");
        }
        const auto matchesOriginal = [&]() {
            const Surface shown = display.renderer.getScreenshot();
            if (!shown.get()) throw std::runtime_error("Could not read the screenshot confirmation frame");
            const auto pixels = shown.getPixels();
            return std::equal(src.begin(), src.end(), pixels.begin(), pixels.end());
        };
        const auto first = display.takeScreenshot(game, directory);
        display.present(game, display.screenshotNoticeUntil - std::chrono::milliseconds(1));
        if (matchesOriginal()) throw std::runtime_error("Screenshot confirmation did not appear");

        const auto file = display.takeScreenshot(game, directory);
        if (first == file || first.extension() != ".png" || file.extension() != ".png" || !fs::is_regular_file(first))
            throw std::runtime_error("Consecutive screenshots did not produce separate PNG files");
        display.present(game, display.screenshotNoticeUntil);
        if (!matchesOriginal()) throw std::runtime_error("Screenshot confirmation did not clear");

        std::ifstream in(file, std::ios::binary);
        const std::string bytes(std::istreambuf_iterator<char>(in), {});
        std::vector<uint32_t> decoded(static_cast<size_t>(src.getWidth()) * src.getHeight());
        png_image png{};
        png.version = PNG_IMAGE_VERSION;
        const bool header = png_image_begin_read_from_memory(&png, bytes.data(), bytes.size()) != 0;
        png.format = PNG_FORMAT_RGBA;
        const bool read = header && png.width == static_cast<png_uint_32>(src.getWidth()) &&
                          png.height == static_cast<png_uint_32>(src.getHeight()) &&
                          png_image_finish_read(&png, nullptr, decoded.data(), 0, nullptr) != 0;
        png_image_free(&png);
        if (!read || !std::equal(src.begin(), src.end(), decoded.begin(), decoded.end()))
            throw std::runtime_error("Saved PNG differs from the original framebuffer");
    }

    std::vector<uint32_t> captureView(Display &display, Game &game, const fs::path &screenshotDir = {})
    {
        const Surface image = display.capture(game);
        if (!image.get())
        {
            throw std::runtime_error("Could not read the renderer's framebuffer");
        }
        const auto src = image.getPixels();
        if (!screenshotDir.empty()) checkScreenshot(display, game, image, screenshotDir);
        const Rect canvas = display.window.getLetterboxRect();
        std::vector<uint32_t> result;
        result.reserve(ScreenWidth * ScreenHeight);
        for (int y = 0; y < ScreenHeight; ++y)
        {
            for (int x = 0; x < ScreenWidth; ++x)
            {
                result.push_back(src.get(canvas.x + (2 * x + 1) * canvas.width / (2 * ScreenWidth),
                                         canvas.y + (2 * y + 1) * canvas.height / (2 * ScreenHeight)));
            }
        }
        return result;
    }

    void checkOpeningOrientation(Game &game, Display &display, const std::vector<uint32_t> &opening)
    {
        const Camera spawn = game.camera;
        const RenderCamera view = spawn.toRenderCamera(display.options.getGraphics_VerticalFOV(),
                                                       display.window.getSceneViewAspectRatio());
        const Double3 door = mapToWorld(19.5, 28.5, 0.5) - view.worldPoint;
        const Double3 wall = mapToWorld(16.5, 27.5, 0.5) - view.worldPoint;
        if (!MathUtils::almostEqual(door.dot(view.forward), 3.0) || !MathUtils::almostEqual(wall.dot(view.right), 1.0))
            throw std::runtime_error("Expected the opening door ahead and the adjacent wall on the right");

        Camera strafe = spawn;
        moveCamera(*game.level, strafe, 0.0, 1.0);
        if (strafe.y != spawn.y) throw std::runtime_error("A right strafe crossed the opening wall");
        moveCamera(*game.level, strafe, 0.0, -1.0);
        if (strafe.y != spawn.y + 1.0) throw std::runtime_error("A left strafe missed the open floor");

        turnCamera(game.camera, std::numbers::pi / 2.0, 0.0, 0.0);
        const auto turned = captureView(display, game);
        const auto arrow = game.level->palette[6].toRGBA();
        if (!MathUtils::almostEqual(game.camera.forward().y, -1.0) ||
            opening[147 * ScreenWidth + 281] != arrow || turned[145 * ScreenWidth + 283] != arrow)
            throw std::runtime_error("A right quarter-turn should move the opening scanner arrow from left to up");
        game.camera = spawn;
    }

    void checkDoor(Game &game, Display &display, Int2 cell, ArenaDoorType type)
    {
        Level &level = *game.level;
        const Door &door = level.doors.at(cell.y * level.width + cell.x);
        const Camera approach{cell.x - 0.85, cell.y + 0.5, 0.0};
        const auto step = [&](int ticks) {
            for (int i = 0; i < ticks; ++i) game.updateLevel(ActorSystem::Tick);
        };
        const auto doorway = [&]() {
            const auto view = captureView(display, game);
            return std::vector<uint32_t>(view.begin() + 55 * ScreenWidth, view.begin() + 90 * ScreenWidth);
        };
        game.camera = approach;
        const auto closed = doorway();
        if (door.type != type || !level.blocksActor(cell.x, cell.y) || !game.useDoor() || game.useDoor())
        {
            throw std::runtime_error("Could not activate a closed Ground Level door exactly once");
        }
        step(2);
        const auto moving = doorway();
        step(Door::LastFrame);
        const auto open = doorway();
        moveCamera(level, game.camera, 1.35, 0.0);
        if (closed == moving || moving == open || closed == open ||
            game.camera.x <= cell.x || door.frame() != Door::LastFrame)
        {
            throw std::runtime_error("Ground Level door did not animate and allow passage");
        }
        game.camera.x = cell.x - 2.5;
        step(3);
        const int closing = door.frame();
        game.camera = approach;
        step(1);
        if (closing <= 0 || closing >= Door::LastFrame || door.frame() <= closing)
        {
            throw std::runtime_error("Ground Level door did not reopen when approached during closing");
        }
        game.camera.x = cell.x - 2.5;
        step(2 * Door::LastFrame);
        if (door.frame() != 0 || !level.blocksActor(cell.x, cell.y))
        {
            throw std::runtime_error("Ground Level door did not close and restore collision");
        }
    }

    void checkLevelInteractions(Game &game, Display &display)
    {
        // The two ground-floor corners have opposite diagonals and an open approach from the north.
        for (const int x : {46, 52})
        {
            Camera probe{x + (x == 46 ? 0.82 : 0.18), 7.8, std::numbers::pi / 2};
            for (int step = 0; step < 24; ++step) moveCamera(*game.level, probe, 0.05, 0.0);
            if (probe.y < 8.55 || probe.y >= 8.625)
                throw std::runtime_error("Incorrect diagonal collision on the ground floor");
            const Double2 start(probe.x, 7.8);
            if (!game.level->blocksSight(x, 8) || game.level->crossesDiagonal(start, {probe.x, 8.5}) ||
                !game.level->crossesDiagonal(start, {probe.x, 8.95}))
                throw std::runtime_error("Incorrect diagonal shot obstruction on the ground floor");
        }
        const auto approach = [&](int x, int y, double angle) {
            game.camera = {x + 0.5 - 0.7 * std::cos(angle), y + 0.5 - 0.7 * std::sin(angle), angle};
            game.movePlayer(0, 0);
        };
        const auto cross = [&](int x, int y, double angle, int destination) {
            approach(x, y, angle);
            const Camera from = game.camera;
            game.movePlayer(0.12, 0);
            if (game.level->number != destination || game.camera.x != from.x || game.camera.y != from.y ||
                std::cos(game.camera.angle - angle) > -0.999)
            {
                throw std::runtime_error("Stair did not reach the matching landing on floor " + std::to_string(destination));
            }
        };
        constexpr double south = std::numbers::pi / 2, north = -south;
        game.camera = {16.5, 29.95, south};
        const int before = game.level->actors.stats.ammo[PlayerStats::Bullets];
        game.movePlayer(0.12, 0);
        const int ammo = game.level->actors.stats.ammo[PlayerStats::Bullets];
        game.movePlayer(0, 0);
        if (ammo < before + 10 || ammo > before + 30 || game.level->actors.stats.ammo[PlayerStats::Bullets] != ammo)
        {
            throw std::runtime_error("Ground Level ammunition pickup was missed or collected twice");
        }

        approach(98, 60, 0);
        game.camera.angle = std::numbers::pi;
        game.movePlayer(-0.12, 0);
        if (game.level->number != 1) throw std::runtime_error("Backing into a stair changed floors");
        cross(98, 60, 0, 2);
        game.movePlayer(0.12, 0);
        if (game.level->number != 2) throw std::runtime_error("Walking off the landing retriggered the stair");
        cross(39, 98, south, 1);
        cross(39, 98, south, 2);
        cross(28, 59, south, 3);
        cross(82, 9, north, 4);
        approach(4, 43, south);
        game.movePlayer(0.12, 0);
        if (game.level->number != 4 || game.hud.notice.text != "ACCESS CARD REQUIRED")
        {
            throw std::runtime_error("Sublevel 4 allowed descent without its access card");
        }
        cross(82, 9, north, 3);
        cross(82, 9, north, 4);
        const int score = game.level->actors.stats.score;
        const Camera cardView{52.8, 21.5, std::numbers::pi};
        game.camera = cardView;
        const auto withCard = captureView(display, game);
        game.camera.x = 52.05;
        game.movePlayer(0.12, 0);
        game.camera = cardView;
        const auto afterPickup = captureView(display, game);
        if (game.level->actors.stats.score != score + 300 ||
            std::equal(withCard.begin() + 70 * ScreenWidth, withCard.end(), afterPickup.begin() + 70 * ScreenWidth))
        {
            throw std::runtime_error("Sublevel 4 access card did not award points and disappear from the scene");
        }
        cross(4, 43, south, 5);
        cross(4, 43, south, 4);
        if (game.level->pickupAt(21 * game.level->width + 51) != Pickup::None ||
            game.level->actors.stats.ammo[PlayerStats::Bullets] != ammo || game.level->actors.stats.score != score + 300)
        {
            throw std::runtime_error("Backtracking lost inventory or restored a cleared access card");
        }
        cross(82, 9, north, 3);
        cross(28, 59, south, 2);
        cross(98, 60, 0, 1);
    }

    void checkLighting(Game &game, Display &display, const std::vector<uint32_t> &opening)
    {
        auto &level = *game.level;
        if (level.lights.size() != 36 || level.lights.front() != LevelLight{{3904, 576}, 320})
            throw std::runtime_error("Incorrect Ground Level fixtures");

        Level empty;
        empty.width = empty.height = 100;
        SceneLighting light;
        const Int2 player(64 * 128, 24 * 128);
        light.update(empty, player, {64, 0});
        const auto row = [&](LitSurface surface, int cells) {
            const int size = light.mapSize(surface);
            return light.maps[static_cast<int>(surface)][(24 + cells) * (size / light.Extent)];
        };
        if (row(LitSurface::North, 3) != 0 || row(LitSurface::South, 3) != 8 ||
            row(LitSurface::Horizontal, 6) != 5 || row(LitSurface::Horizontal, 9) != 13 ||
            light.spriteShade(player + Int2(0, 6 * 128)) != 6)
            throw std::runtime_error("Incorrect retail shadow or light falloff across the floating origin");

        level.actors.muzzleFlash = true;
        const auto flash = captureView(display, game);
        level.actors.muzzleFlash = false;
        if (std::equal(flash.begin() + 70 * ScreenWidth, flash.begin() + 120 * ScreenWidth, opening.begin() + 70 * ScreenWidth) ||
            !std::equal(flash.begin() + 155 * ScreenWidth, flash.end(), opening.begin() + 155 * ScreenWidth) ||
            captureView(display, game) != opening)
            throw std::runtime_error("Muzzle lighting did not brighten the room for one frame or changed the HUD");
    }

    void checkShotImpacts()
    {
        Level level;
        level.width = 16;
        level.height = 3;
        level.walls.resize(level.width * level.height);
        level.floors.resize(level.walls.size());
        const int wall = level.width + 3;
        level.walls[wall] = 0x0101;
        level.itemFlats.fill(-1);
        level.itemFlats[40] = 0;
        level.sprites.push_back({16, 16, std::vector<uint8_t>(16 * 16, 1)});
        level.flats.assign(3, FlatDefinition{0, 1}); // Three Beretta spark variants.

        const auto fire = [&](Camera camera, bool freeLook = true) {
            level.impacts.clear();
            level.actors.weapon.animation.setStateIndex(EquippedWeapon::Ready);
            EncounterEvents events;
            level.actors.fire(level, camera, freeLook, events);
        };
        const auto expect = [&](Int2 position, double elevation) {
            if (level.impacts.size() != 1 || level.impacts.front().position != position ||
                !MathUtils::almostEqual(level.impacts.front().elevation, elevation))
                throw std::runtime_error("Expected shot impact at " + std::to_string(position.x) + ", " +
                    std::to_string(position.y) + " with elevation " + std::to_string(elevation));
        };
        // The near face is x=384 in game units. Both distances must give the same contact.
        fire({2.25, 1.5, 0});
        expect({383, 192}, 0.4375);
        fire({2.8125, 1.5, 0});
        expect({383, 192}, 0.4375);
        fire({2.25, 1.5, 0}, false);
        expect({319, 192}, 0.5); // Retail stops at the last clear sample.
        fire({4.25, 1.5, std::numbers::pi - std::atan(0.5)});
        expect({513, 208}, 0.4375);
        fire({2.25, 1.5, 0, std::atan(0.25)});
        expect({383, 192}, 0.625);
        fire({2.5, 1.5, 0, std::atan(-2.0)});
        expect({351, 192}, 0.0);
        fire({2.5, 1.5, 0, std::atan(2.0)});
        expect({351, 192}, 0.875);

        level.walls[wall] = 0x1801; // A platform one quarter cell high.
        auto &tile = level.tiles.emplace_back();
        tile.fill(0);
        fire({2.75, 1.5, 0, std::atan(-0.5)});
        expect({415, 192}, 0.1875);
        // The side uses rows 48..63. This shot crosses its west face at height 17/128, in row 55.
        const Camera sideShot{3.0 - 47.0 / 128.0, 1.5, 0, -std::numbers::pi / 4};
        tile[55 * TileSize + 32] = 1;
        fire(sideShot);
        expect({383, 192}, 9.0 / 128.0);
        tile[55 * TileSize + 32] = 0;
        fire(sideShot);
        expect({400, 192}, 0.0);
        level.walls[wall] = 0xD001;
        fire({2.875, 1.25, 0});
        expect({415, 160}, 0.4375); // The diagonal crosses the sightline at x=3.25.
        level.walls[wall] = 0xA0C1; // A cutout on the west edge, with a solid wall behind it.
        level.walls[wall + 1] = 0x0101;
        fire({2.8125, 1.5, 0});
        expect({511, 192}, 0.4375);
        tile[32 * TileSize + 32] = 1;
        fire({2.8125, 1.5, 0});
        expect({383, 192}, 0.4375);
        level.walls[wall + 1] = 0;
        level.walls[wall] = 0xB001;
        auto &door = level.doors.try_emplace(wall, level, 3, 1).first->second;
        door.facing = VoxelFacing2D::NegativeX;
        fire({2.8125, 1.5, 0});
        expect({447, 192}, 0.4375); // The closed panel runs through the center of the cell.
        level.walls[wall] = 0x8003;
        level.flats.push_back({0, 1, 1}); // Solid, indestructible prop.
        level.placements.push_back({3, 1, 3, 0.4375, false});
        fire({2.8125, 1.5, 0});
        expect({447, 192}, 0.4375);
        fire({4.25, 1.5, 0});
        if (!level.impacts.empty()) throw std::runtime_error("Shot into open space created an impact");

        // Looking along +map X, the right half of this prop lies toward -map Y.
        auto &sprite = level.sprites.front();
        std::fill(sprite.pixels.begin(), sprite.pixels.end(), 0);
        sprite.pixels[8 * sprite.width + 12] = 1;
        constexpr double offset = 4.0 / ActorSystem::Units;
        if (level.actors.aim(level, {2.8125, 1.5 - offset, 0}, true).scenery != 0 ||
            level.actors.aim(level, {2.8125, 1.5 + offset, 0}, true).scenery >= 0)
            throw std::runtime_error("Crosshair sampled the wrong side of an asymmetric sprite");
    }

    void checkEnemyWaypoint(const ActorSystem &actors, const Actor &source)
    {
        Level room;
        room.width = room.height = 3;
        room.walls.resize(room.width * room.height);
        room.floors.resize(room.walls.size());
        Actor &actor = room.actors.instances.emplace_back();
        actor.type = source.type;
        actor.health = actor.maxHealth();
        actor.animation = source.animation;
        actor.animation.setStateIndex(0);
        const bool skimmer = actor.type == ActorType::Skimmer;
        const Int2 goal(192, 192);
        actor.position = goal - Int2(0, skimmer ? 32 : 12);
        actor.waypoint = goal;
        actor.heading = 0; // Walking along +map Y crosses a player looking along +map X from right to left.
        actor.active = true;
        actor.cooldown = 3;
        const Camera camera{1.25, 1.5, 0.0};
        EncounterEvents events;
        room.actors.step(room, camera, events, false, false);
        if (actor.position != goal || actor.heading != 0)
            throw std::runtime_error(std::string(actor.info().name) + " overshot or turned during its last step");

        const auto &art = actors.definitions[static_cast<int>(actor.type)];
        const int profile = art.firstSprite +
            art.animation.getLinearizedKeyframeIndex(0, skimmer ? 0 : 2, skimmer ? 2 : actor.frame);
        const auto facingLeft = actors.view(actor, goal - Int2(32, 0)), facingRight = actors.view(actor, goal + Int2(32, 0));
        if (facingLeft.sprite != profile || !facingLeft.mirrored || facingRight.sprite != profile || facingRight.mirrored)
            throw std::runtime_error(std::string(actor.info().name) + " showed the wrong profile while crossing the player");

        room.actors.step(room, camera, events, false, false);
        if (actor.position != goal)
            throw std::runtime_error(std::string(actor.info().name) + " stepped backwards after reaching its waypoint");

        const int offset = skimmer ? 24 : 8;
        actor.position = goal + Int2(offset, offset);
        actor.waypoint = goal;
        actor.heading = 320; // Toward both decreasing map coordinates.
        room.actors.step(room, camera, events, false, false);
        if (actor.position != goal || actor.heading != 320)
            throw std::runtime_error(std::string(actor.info().name) + " missed its waypoint on a diagonal");

        const Int2 atWall(goal.x, 2 * ActorSystem::Units - std::max(1, actor.wallRadius()));
        room.walls[2 * room.width + 1] = 0x0101;
        actor.position = atWall;
        actor.waypoint = atWall + Int2(0, 1);
        actor.heading = 0;
        room.actors.step(room, camera, events, false, false);
        if (actor.position != atWall || actor.waypoint)
            throw std::runtime_error(std::string(actor.info().name) + " failed to abandon a blocked final step");
    }

    void checkInfiltratorEncounter(Edition edition)
    {
        auto level = loadLevel(edition, edition == Edition::Retail ? 3 : 4);
        auto &actors = level.actors;
        const auto type = ActorType::Infiltrator;
        if (edition == Edition::Demo && !actors.definitions[static_cast<int>(type)].exposed) return;
        constexpr int units = ActorSystem::Units;
        level.width = 20;
        level.height = 8;
        level.boxScale = 256;
        level.ceilingUnits = 100;
        level.walls.assign(level.width * level.height, 0);
        level.floors.assign(level.walls.size(), 0);
        level.placements.clear();
        level.doors.clear();
        actors.instances.clear();
        actors.spawn(type, 15, 3, edition);
        Actor &enemy = actors.instances.front();
        enemy.heading = 384;
        actors.random.srand(17);
        EncounterEvents events;
        const auto expectContact = [&](Camera camera, bool visible) {
            // The activation tick evaluates sight before the enemy takes a step.
            enemy.active = false;
            actors.step(level, camera, events, false, false);
            if (enemy.seesPlayer != visible || (actors.aim(level, camera, false).actor == 0) != visible ||
                (actors.aim(level, camera, true).actor == 0) != visible)
                throw std::runtime_error("Infiltrator sight and targeting disagreed with the clear line of fire");
        };
        const Camera corridor{2.5, 3.5, 0.0}; // Thirteen clear cells to a standing Infiltrator.
        const Int2 spawn = enemy.position;
        const int spawnCell = 3 * level.width + 15;
        const int marker = level.itemFlats[12 + static_cast<int>(type)];
        level.walls[spawnCell] = 0x8000 | marker;
        level.flats[marker].flags |= 1;
        if (level.blocksSight(15, 3) || level.blocksMovementMask(spawn, true))
            throw std::runtime_error("The original spawn marker blocked the living Infiltrator");
        expectContact(corridor, true);
        actors.weapon = EquippedWeapon(WeaponType::Vtec);
        actors.stats.watts = 50;
        actors.weapon.animation.setStateIndex(EquippedWeapon::Ready);
        actors.fire(level, corridor, true, events);
        if (enemy.health != enemy.maxHealth() - (50 - enemy.info().resistance))
            throw std::runtime_error("A clear shot at a distant Infiltrator did no damage");
        enemy.frame = 4;
        actors.step(level, corridor, events, false, false);
        if (enemy.position.x >= spawn.x) throw std::runtime_error("A distant Infiltrator did not approach the player");

        enemy.position = spawn;
        enemy.heading = 384;
        enemy.frame = 2;
        expectContact({0.25, 3.5, 0.0}, false); // Outside the 15-cell activation range.
        const int cover = 3 * level.width + 13;
        level.walls[cover] = 0x0101;
        expectContact(corridor, false);
        level.walls[cover] = 0;
        const int flat = static_cast<int>(level.flats.size());
        level.flats.push_back({static_cast<int>(level.sprites.size()), 1, 1});
        level.sprites.push_back({32, 128, std::vector<uint8_t>(32 * 128, 1)});
        level.placements.push_back({13, 3, flat, 0.0, true});
        expectContact(corridor, false);
        std::fill_n(level.sprites.back().pixels.begin(), 80 * 32, 0); // Lower body covered, torso visible.
        expectContact(corridor, true);
        level.placements.clear();

        const int wall = 3 * level.width + 6;
        level.walls[wall] = 0xD001;
        enemy.position = {6 * units + 16, 3 * units + 96};
        const Camera besideDiagonal{2.5, 2.875, std::atan2(0.875, 3.625)};
        expectContact(besideDiagonal, true);
        enemy.cooldown = 0;
        actors.step(level, besideDiagonal, events, false, false);
        if (enemy.pose != Actor::Attack) throw std::runtime_error("An exposed Infiltrator stayed idle beside a diagonal");
        enemy.pose = Actor::Walk;
        enemy.frame = 2;
        expectContact({9.5, 3.75, std::numbers::pi}, false);
        const Int2 besideWall(6 * units + 23, 3 * units + 89); // Just over one body radius from the diagonal.
        enemy.position = besideWall;
        enemy.waypoint = besideWall + Int2(units, -units);
        enemy.frame = 4;
        actors.step(level, besideDiagonal, events, false, false);
        if (enemy.position != besideWall || enemy.waypoint)
            throw std::runtime_error("An Infiltrator stepped into a diagonal wall");

        // A diagonal stride into the west face of a solid wall should slide along it at body clearance.
        level.walls[wall] = 0x0101;
        const Int2 tangent(6 * units - enemy.wallRadius(), 3 * units + 32);
        enemy.position = tangent;
        enemy.waypoint = tangent + Int2(units, units);
        enemy.frame = 4;
        actors.step(level, corridor, events, false, false);
        if (enemy.position.x != tangent.x || enemy.position.y <= tangent.y)
            throw std::runtime_error("An Infiltrator clipped into a wall or lost its slide along it");
        enemy.position.x = 6 * units - 1; // Position permitted in older saves.
        actors.restoreWallClearance(level);
        if (enemy.position.x > tangent.x || enemy.position.x / units != 5 || enemy.waypoint)
            throw std::runtime_error("A saved Infiltrator was left in the wall");
        enemy.position = {6 * units + 64, 3 * units + 64};
        actors.restoreWallClearance(level);
        if (level.blocksActor(enemy.position.x / units, enemy.position.y / units))
            throw std::runtime_error("A saved Infiltrator could not leave a solid cell");

        level.walls[wall] = 0xB001;
        auto &door = level.doors.try_emplace(wall, level, 6, 3).first->second;
        enemy.position = tangent;
        enemy.waypoint = tangent + Int2(units, 0);
        actors.step(level, corridor, events, false, false);
        if (enemy.position.x <= tangent.x || door.stateType != VoxelDoorAnimationStateType::Opening || !actors.occupiesCell({6, 3}))
            throw std::runtime_error("An Infiltrator failed to open and occupy a doorway at body clearance");
        enemy.active = false;
        if (!actors.occupiesCell({6, 3})) throw std::runtime_error("A door could close on a dormant Infiltrator");
        enemy.active = true;

        level.walls[wall] = 0x1800; // A walkable quarter-cell platform.
        level.boxSides[0] = static_cast<int>(level.tiles.size());
        level.tiles.emplace_back().fill(1);
        enemy.position = tangent;
        enemy.waypoint = tangent + Int2(units, 0);
        actors.step(level, corridor, events, false, false);
        if (enemy.position.x <= tangent.x || enemy.elevation != units / 4)
            throw std::runtime_error("An Infiltrator walked into the side of a low platform");

        enemy.exposed = true;
        const auto &art = *actors.definitions[static_cast<int>(type)].exposed;
        // First and last opaque rows of CSM101X6.CFA in the CD and demo.
        constexpr struct { Actor::Pose pose; int frame, firstRow, lastRow; } fall[] = {
            {Actor::Falling, 0, 21, 122}, {Actor::Falling, 1, 72, 140},
            {Actor::Down, 2, 97, 144}, {Actor::Rising, 3, 56, 134}
        };
        for (const auto &[pose, frame, firstRow, lastRow] : fall)
        {
            enemy.pose = pose;
            enemy.frame = frame;
            const auto view = actors.view(enemy, spawn);
            const int sprite = art.firstSprite + art.animation.getLinearizedKeyframeIndex(art.actionState, 0, frame);
            const int h = level.sprites[sprite].height;
            const double bottom = view.elevation + (h - lastRow - 1) * view.scale.y;
            const double top = view.elevation + (h - firstRow) * view.scale.y;
            if (view.sprite != sprite || view.scale.x != 0.75 || !MathUtils::almostEqual(bottom, enemy.elevation) ||
                !MathUtils::almostEqual(top, enemy.elevation + (h - firstRow) * 0.75 - 22.0))
                throw std::runtime_error("An Infiltrator knockdown frame did not fit its support and original height");
        }
    }

    void checkSkimmerShots(Edition edition)
    {
        auto level = loadLevel(edition, 4);
        auto &actors = level.actors;
        actors.instances.clear();
        actors.spawn(ActorType::Skimmer, 57, 3, edition);
        Actor &skimmer = actors.instances.front();
        skimmer.active = true;
        checkEnemyWaypoint(actors, skimmer);
        const auto sight = [&](double playerY) {
            const double x = 54.25;
            const double dx = skimmer.position.x / double(ActorSystem::Units) - x;
            const double dy = skimmer.position.y / double(ActorSystem::Units) - playerY;
            const double height = (skimmer.elevation + 20.5) / ActorSystem::Units;
            return Camera{x, playerY, std::atan2(dy, dx), std::atan2(height - 0.5, std::hypot(dx, dy))};
        };
        // From the same player cell one ray clears the corner at (55, 5) and the other hits its west face.
        const Camera clear = sight(5.25), blocked = sight(5.75);
        if (actors.aim(level, clear, true).actor != 0 || actors.aim(level, blocked, true).actor >= 0 ||
            actors.aim(level, clear, false).actor >= 0)
            throw std::runtime_error("Incorrect Skimmer visibility at the floor-four wall corner");

        const auto shoot = [&](const Camera &camera, uint32_t seed) {
            level.impacts.clear();
            actors.random.srand(seed);
            actors.weapon.animation.setStateIndex(EquippedWeapon::Ready);
            EncounterEvents events;
            actors.fire(level, camera, true, events);
        };
        const auto &accuracy = actors.stats.accuracy[static_cast<int>(WeaponType::Beretta)];
        shoot(blocked, 51);
        if (accuracy.hits != 0 || skimmer.health != skimmer.maxHealth() || level.impacts.size() != 1 ||
            level.impacts.front().position.x != 55 * ActorSystem::Units - 1)
            throw std::runtime_error("The wall should take the shot in front of the Skimmer");
        shoot(clear, 31); // The minimum Beretta roll matches the Skimmer's armor.
        if (accuracy.hits != 1 || skimmer.health != skimmer.maxHealth() || !level.impacts.empty())
            throw std::runtime_error("A glancing Skimmer hit showed damage");
        shoot(clear, 51); // A 30-point roll deals 10 damage after armor.
        if (accuracy.hits != 2 || skimmer.health != skimmer.maxHealth() - 10 || level.impacts.size() != 1 ||
            level.impacts.front().position != skimmer.position)
            throw std::runtime_error("An exposed Skimmer did not take damage at the impact");
    }

    void checkFurnitureMovement(Level &level, const Actor &terminator)
    {
        constexpr int units = ActorSystem::Units;
        auto &obstacle = level.walls[59 * level.width + 2];
        const uint16_t table = obstacle;
        ActorSystem walkers;
        Actor &walker = walkers.instances.emplace_back(terminator);
        const Int2 start(2 * units + units / 2, 60 * units + 50); // T-800's body touches the south edge here.
        const Int2 goal = start - Int2(0, 8);
        EncounterEvents events;
        const auto approach = [&](const char *surface, bool blocked, double floor = 0.0) {
            Camera player{2.5, 60.1875, -std::numbers::pi / 2};
            moveCamera(level, player, 0.0625, 0.0);
            if (player.y != (blocked ? 60.1875 : 60.125) || player.elevation != floor)
                throw std::runtime_error(std::string("Incorrect player clearance at ") + surface);

            walker.position = start;
            walker.elevation = 0;
            walker.active = true;
            walker.frame = 4;
            walker.waypoint = goal;
            walkers.step(level, player, events, false, false);
            if (walker.position != (blocked ? start : goal) || walker.elevation != MathUtils::ceilToInt(floor * units))
                throw std::runtime_error(std::string("Incorrect Terminator clearance at ") + surface);
        };
        approach("the floor-eight table", true);

        // Older saves can have feet at ground height while the body already overlaps the table.
        const double tabletop = level.platform(table).top;
        Camera saved{2.5, 60.125, std::numbers::pi / 2};
        moveCamera(level, saved, 0.0, 0.0);
        walker.position = goal;
        walkers.restoreWallClearance(level);
        if (saved.elevation != tabletop || walker.elevation != MathUtils::ceilToInt(tabletop * units))
            throw std::runtime_error("A saved player or Terminator was left inside a table");
        moveCamera(level, saved, 0.125, 0.0);
        walker.waypoint = start;
        walkers.step(level, saved, events, false, false);
        if (saved.y != 60.25 || saved.elevation != 0.0 || walker.position != start || walker.elevation != 0)
            throw std::runtime_error("A saved player or Terminator could not step off a table");

        obstacle = 0x7022; // Tall solid block also used on this floor.
        approach("a tall block", true);
        obstacle = 0x1800; // Low solid step, reached before the center crosses the cell edge.
        approach("a low step", false, level.platform(obstacle).top);
        obstacle = 0x0700; // Overhead slab with room to walk underneath.
        approach("an overhead slab", false);
        obstacle = table;
    }

    void checkLevelEightTables()
    {
        auto level = loadLevel(Edition::Retail, 8);
        auto &actors = level.actors;
        const auto enemy = std::find_if(actors.instances.begin(), actors.instances.end(), [](const Actor &actor) {
            return actor.type == ActorType::Terminator && actor.position / ActorSystem::Units == Int2(2, 60);
        });
        if (enemy == actors.instances.end()) throw std::runtime_error("Missing Terminator beside the floor-eight tables");
        checkFurnitureMovement(level, *enemy);
        const int index = static_cast<int>(enemy - actors.instances.begin());
        enemy->active = true;
        enemy->position.y -= 3 * ActorSystem::Units / 4; // Overlap the table in the adjacent cell (2, 59).
        const Double2 target = Double2(enemy->position.x, enemy->position.y) / ActorSystem::Units;
        const auto aimFrom = [&](double x, double y, double height = 0.125) {
            const Double2 delta = target - Double2(x, y);
            return Camera{x, y, std::atan2(delta.y, delta.x), std::atan2(height - 0.5, delta.length())};
        };
        if (actors.aim(level, aimFrom(4.375, 57.5, 0.5), true).actor != index)
            throw std::runtime_error("Standing Terminator could not be targeted above the table");
        enemy->pose = Actor::Down;
        enemy->frame = 2;
        enemy->health = -1;
        const Camera gap = aimFrom(1.5, 56.5), leg = aimFrom(4.8125, 58.5), tabletop = aimFrom(4.375, 57.5);
        actors.weapon = EquippedWeapon(WeaponType::Vtec);
        actors.stats.watts = 75;
        EncounterEvents events;
        const auto shoot = [&](const Camera &camera, bool freeLook) {
            actors.weapon.animation.setStateIndex(EquippedWeapon::Ready);
            actors.fire(level, camera, freeLook, events);
        };
        for (bool freeLook : {false, true})
        {
            const int health = enemy->health;
            shoot(leg, freeLook);
            shoot(tabletop, freeLook);
            if (enemy->health != health) throw std::runtime_error("A shot went through a table leg or tabletop");
            shoot(gap, freeLook);
            if (enemy->health >= health) throw std::runtime_error("A shot missed the exposed Terminator under the tables");
        }
        if (!actors.defeated.test(index))
            throw std::runtime_error("Could not finish the fallen Terminator through a gap between the table legs");
    }

    void checkScenery(Game &game, Display &display, const fs::path &directory)
    {
        auto &level = *game.level;
        auto &actors = level.actors;
        if (level.flats.at(6).frameCount != 28 || level.flats.at(55).frameCount != 14)
            throw std::runtime_error("Incorrect security camera or fountain frame count");
        actors.ticks = 0;
        game.camera = {36.5, 28.5, 0};
        const auto fountain = captureView(display, game);
        ++actors.ticks;
        if (fountain == captureView(display, game)) throw std::runtime_error("Ground Level fountain did not animate");
        actors.ticks = 0;
        const auto shoot = [&](uint32_t seed, bool freeLook) {
            actors.random.srand(seed);
            actors.weapon.animation.setStateIndex(EquippedWeapon::Ready);
            EncounterEvents events;
            actors.fire(level, game.camera, freeLook, events);
            return events.sounds;
        };
        const auto debris = [&](int flat) { return !level.impacts.empty() && level.impacts.back().flat == flat; };
        // A 20-point Beretta hit leaves the sofa intact. A single 45-point hit breaks it.
        game.camera = {39.5, 8.5, 0};
        const int sofa = 8 * level.width + 41;
        for (int i = 0; i < 3; ++i) shoot(31, false);
        if (level.walls[sofa] != 0x8003 || shoot(19, false) != std::vector<int>{0, 0} ||
            level.walls[sofa] != 0x8004 || !debris(5))
            throw std::runtime_error("Incorrect single-shot threshold or sofa wreckage");
        game.camera = {62.5, 35.5, std::numbers::pi};
        if (shoot(29, false) != std::vector<int>{29, 0} || !debris(2))
            throw std::runtime_error("Incorrect stereo destruction sound or debris");
        game.camera = {61.5, 5.5, std::numbers::pi / 2};
        if (actors.aim(level, game.camera, true).scenery >= 0)
            throw std::runtime_error("A level shot selected the ceiling-mounted camera");
        game.camera.pitch = std::atan2(0.9 + 6.5 / 128.0 - 0.5, 2.0);
        const int cameraCell = 7 * level.width + 61;
        if (shoot(31, true) != std::vector<int>{28, 0} || level.walls[cameraCell] != 0x8007 ||
            !debris(8) || level.impacts.back().elevation != 0.9)
            throw std::runtime_error("Incorrect security camera height, wreckage or sound");
        game.updateLevel(2 * ActorSystem::Tick);
        const auto checkpoint = directory / "scenery-checkpoint";
        const auto view = captureView(display, game);
        saveGame(directory, checkpoint, "Broken camera", game);
        static_cast<GameSession &>(game) = loadGame(checkpoint);
        game.enterLevel();
        if (game.level->destroyedScenery.size() != 3 || game.level->impacts.empty() ||
            game.level->impacts.back().flat != 8 || game.level->impacts.back().frame != 2 || captureView(display, game) != view)
            throw std::runtime_error("Saving during destruction lost the wreckage or animation");
        const auto cross = [&]() {
            game.camera = {97.8, 60.5, 0};
            game.movePlayer(0, 0);
            game.movePlayer(0.12, 0);
        };
        cross();
        if (game.level->number != 2) throw std::runtime_error("Could not leave the Ground Level");
        saveGame(directory, checkpoint, "Upstairs", game);
        static_cast<GameSession &>(game) = loadGame(checkpoint);
        game.enterLevel();
        cross();
        if (game.level->number != 1 || game.level->walls[cameraCell] != 0x8007 || game.level->walls[sofa] != 0x8004)
            throw std::runtime_error("Returning to the Ground Level restored destroyed scenery");
        auto &ground = *game.level;
        auto &combat = ground.actors;
        game.camera = {19.5, 36.5, std::numbers::pi};
        for (int grenade = 0; grenade < 3; ++grenade)
        {
            combat.instances.clear();
            combat.defeated.reset();
            combat.spawn(ActorType::Seeker, 17, 36);
            combat.spawn(ActorType::Seeker, 17, 36);
            for (auto &enemy : combat.instances) enemy.active = true;
            combat.instances[1].position.y += 30;
            combat.weapon = EquippedWeapon(WeaponType::M30);
            combat.weapon.animation.setStateIndex(EquippedWeapon::Ready);
            combat.stats.grenade = grenade;
            combat.random.srand(17);
            const int low = 50 + 25 * grenade;
            const int damage = low + ArenaRandom(17).next(low + 1) - Enemies[1].resistance;
            EncounterEvents events;
            combat.fire(ground, game.camera, false, events);
            if (combat.instances[0].health != Enemies[1].health - damage || combat.instances[1].health != Enemies[1].health ||
                ground.impacts.empty() || ground.impacts.back().flat != ground.itemFlats[49] + grenade)
                throw std::runtime_error("Incorrect M-30 damage, nearby target or explosion");
        }
        game.newGame();
    }

    void checkSavedGames(Game &game, Display &display, const fs::path &directory)
    {
        const auto crossStair = [&]() {
            game.camera = {97.8, 60.5, 0};
            game.movePlayer(0, 0);
            game.movePlayer(0.12, 0);
        };
        const auto touchSeeker = [&]() {
            const auto &actors = game.level->actors.instances;
            const auto it = std::find_if(actors.begin(), actors.end(), [](const auto &a) { return a.type == ActorType::Seeker; });
            if (it == actors.end()) throw std::runtime_error("Missing Seeker for save check");
            game.camera = {it->position.x / 128.0, it->position.y / 128.0, 0};
            game.updateLevel(2 * ActorSystem::Tick);
            if (!game.level->actors.defeated.any()) throw std::runtime_error("Seeker did not explode on contact");
        };
        crossStair();
        touchSeeker();
        const auto priorKills = game.level->actors.defeated;
        crossStair();
        touchSeeker();
        game.camera = {16.5, 29.95, std::numbers::pi / 2};
        game.movePlayer(0.12, 0);
        game.camera = {18.15, 28.5, 0, 0.1};
        if (!game.useDoor()) throw std::runtime_error("Could not start door for save check");
        game.updateLevel(1.5 * ActorSystem::Tick, true);
        game.fire();
        game.key(SDLK_t);
        game.key(SDLK_m);
        const auto before = captureView(display, game);
        const auto &actors = game.level->actors;
        const int doorCell = 28 * game.level->width + 19;
        if (game.level->number != 1 || actors.stats.accessThrough != 4 ||
            game.level->pickupAt(30 * game.level->width + 16) != Pickup::None ||
            actors.weapon.animation.currentStateIndex != EquippedWeapon::Firing ||
            game.level->doors.at(doorCell).stateType != VoxelDoorAnimationStateType::Opening)
            throw std::runtime_error("Save check did not reach a mid-animation checkpoint");

        game.key(SDLK_ESCAPE);
        game.click({86, 10}); // Setup > Save.
        game.key(SDLK_RETURN);
        game.saveMenu.text("Cancelled");
        game.key(SDLK_ESCAPE);
        if (!listSaves(directory).empty()) throw std::runtime_error("Cancelling created a save file");
        game.click({35, 41}); // << NEW FILE >>
        game.saveMenu.text("Ground checkpoint");
        game.key(SDLK_RETURN);
        const auto slots = listSaves(directory);
        if (slots.size() != 1 || slots[0].description != "Ground checkpoint" || slots[0].floor != 1 ||
            slots[0].score != actors.stats.score) throw std::runtime_error("Incorrect save directory listing");
        game.key(SDLK_ESCAPE);
        game.key(SDLK_ESCAPE);

        auto launched = std::make_unique<Game>(directory, true);
        const auto checkShortcut = [&]() {
            if (launched->screen != Screen::Level) throw std::runtime_error("Expected gameplay with --cheats");
            const auto &stats = launched->level->actors.stats;
            if (!stats.cheats.enabled || stats.cheats.fullMap || stats.cheats.unlimitedAmmo || stats.cheats.noDamage ||
                stats.weapons.count() != 1) throw std::runtime_error("--cheats changed a starting effect or weapon");
            if (launched->hud.cheatNotice != "CHEATS ENABLED (CTRL+1-5)")
                throw std::runtime_error("Missing HUD confirmation for --cheats");
            GameplayInput keys;
            keys.handle(*launched, SDL_SCANCODE_4, true);
            keys.handle(*launched, SDL_SCANCODE_LCTRL, true);
            if (!stats.weapons.all()) throw std::runtime_error("Ctrl+4 still required RGKO with --cheats");
        };
        launched->key(SDLK_n);
        launched->click({160, 100}); // Skip the new-game briefing.
        checkShortcut();
        launched->key(SDLK_ESCAPE);
        launched->key(SDLK_l);
        launched->key(SDLK_RETURN);
        checkShortcut();

        auto restart = std::make_unique<Game>(directory);
        restart->setInterfaceDefaults(display.modernInterface);
        restart->key(SDLK_l);
        const auto menu = captureView(display, *restart);
        const auto hasText = [&](int x, int width) {
            for (int y = 39; y < 46; ++y)
            {
                const auto row = menu.begin() + y * ScreenWidth;
                if (std::any_of(row + x, row + x + width, [&](uint32_t color) { return color != row[27]; })) return true;
            }
            return false;
        };
        if (!hasText(29, 160) || !hasText(192, 16) || !hasText(244, 30))
            throw std::runtime_error("Incomplete save description, floor or score in the retail menu");
        restart->key(SDLK_RETURN);
        if (restart->screen != Screen::Level || restart->defeatedOnFloor.at(2) != priorKills ||
            restart->level->actors.defeated != actors.defeated || restart->level->walls != game.level->walls ||
            restart->level->actors.random.getSeed() != actors.random.getSeed() ||
            captureView(display, *restart) != before)
            throw std::runtime_error("Loading from the main menu did not restore the saved game");

        // Check the next ticks as well as the first frame, including RNG and animation clocks.
        for (int i = 0; i < 10; ++i)
        {
            game.updateLevel(ActorSystem::Tick, true);
            restart->updateLevel(ActorSystem::Tick, true);
        }
        const auto reference = directory / "reference";
        const auto bytes = [](const fs::path &file) {
            std::ifstream in(file, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in), {});
        };
        saveGame(directory, reference, "Later checkpoint", *restart);
        game.key(SDLK_ESCAPE);
        game.key(SDLK_s);
        game.key(SDLK_DOWN);
        game.key(SDLK_RETURN);
        game.saveMenu.text("Later checkpoint");
        game.key(SDLK_RETURN);
        game.key(SDLK_n);
        if (listSaves(directory).at(0).description != "Ground checkpoint")
            throw std::runtime_error("Cancelling an overwrite changed the save");
        game.key(SDLK_RETURN);
        game.saveMenu.text("Later checkpoint");
        game.key(SDLK_RETURN);
        game.key(SDLK_y);
        if (bytes(slots[0].file) != bytes(reference)) throw std::runtime_error("Resumed simulation diverged after loading");

        const auto broken = directory / "GAME0.rsg";
        fs::copy_file(reference, broken);
        fs::resize_file(broken, fs::file_size(broken) / 2);
        game.key(SDLK_ESCAPE);
        game.key(SDLK_l);
        const auto generation = game.levelGeneration;
        const auto ticks = game.level->actors.ticks;
        game.key(SDLK_RETURN);
        if (game.screen != Screen::Slots || game.levelGeneration != generation || game.level->actors.ticks != ticks)
            throw std::runtime_error("A truncated file replaced the active game");
        game.key(SDLK_DOWN);
        game.key(SDLK_RETURN);
        if (game.screen != Screen::Level || game.levelGeneration != generation + 1)
            throw std::runtime_error("Could not load a valid slot after a damaged one");
        game.key(SDLK_ESCAPE);
        game.click({159, 8}); // Setup > Delete.
        game.click({36, 41});
        game.click({180, 115}); // Cancel.
        if (!fs::exists(broken)) throw std::runtime_error("Cancelling a deletion removed the save");
        game.click({36, 41});
        game.click({83, 115}); // Confirm.
        game.key(SDLK_RETURN);
        game.key(SDLK_y);
        if (!listSaves(directory).empty()) throw std::runtime_error("Confirmed deletion left a save in the slot list");
        fs::remove(reference);
        game.newGame();
    }

    void checkFloorTwoEquipment(Game &game, Display &display, const fs::path &directory)
    {
        game.camera = {97.8, 60.5, 0};
        game.movePlayer(0, 0);
        game.movePlayer(0.12, 0);
        if (game.level->number != 2 || game.hud.notice.text != "NEUROSCAN: INDICATES AT LEAST ONE VTEC PART")
            throw std::runtime_error("Missing floor 2 NeuroScan notice");
        auto &actors = game.level->actors;
        const auto step = [&](int ticks, bool held = false) {
            for (int i = 0; i < ticks; ++i) game.updateLevel(ActorSystem::Tick, false, held);
        };
        const auto collect = [&](int x, int y) {
            game.camera = {x + 0.5, y + 0.5, 0};
            game.movePlayer(0, 0);
        };
        step(6);
        game.key(SDLK_F2);
        if (actors.weapon.next != WeaponType::Beretta) throw std::runtime_error("Selected an unowned Uzi");
        const int bullets = actors.stats.ammo[PlayerStats::Bullets], score = actors.stats.score;
        collect(90, 70);
        if (actors.stats.weapons.to_ulong() != 3 || actors.weapon.next != WeaponType::Uzi ||
            actors.weapon.animation.currentStateIndex != EquippedWeapon::Lowering ||
            game.level->pickupAt(70 * game.level->width + 90) != Pickup::None ||
            actors.stats.ammo[PlayerStats::Bullets] != bullets || actors.stats.score != score)
            throw std::runtime_error("Incorrect floor 2 Uzi pickup");

        const auto file = directory / "equipment";
        saveGame(directory, file, "Changing weapons", game);
        auto switching = loadGame(file);
        EncounterEvents events;
        for (int i = 0; i < 12; ++i) switching.level->update(switching.camera, ActorSystem::Tick, events);
        step(12);
        constexpr int ammoLabel = 16 * ScreenWidth + 6; // Ink on the A that stays visible during the damage flash.
        if (switching.level->actors.weapon.type != WeaponType::Uzi || actors.weapon.type != WeaponType::Uzi ||
            actors.weapon.animation.currentStateIndex != EquippedWeapon::Ready ||
            captureView(display, game)[ammoLabel] != game.level->palette[14].toRGBA())
            throw std::runtime_error("Uzi did not finish drawing after pickup or load");
        collect(16, 81);
        if (game.level->pickupAt(81 * game.level->width + 16) != Pickup::Uzi || actors.stats.ammo[PlayerStats::Bullets] != bullets)
            throw std::runtime_error("Duplicate Uzi changed the inventory");
        game.key(SDLK_F1);
        game.key(SDLK_F2); // Cannot interrupt a weapon change.
        step(12);
        if (actors.weapon.type != WeaponType::Beretta ||
            captureView(display, game)[ammoLabel] != game.level->palette[4].toRGBA())
            throw std::runtime_error("Could not switch back to Beretta");
        game.fire();
        step(5, true);
        if (actors.stats.ammo[PlayerStats::Bullets] != bullets - 1) throw std::runtime_error("Beretta repeated while held");
        game.key(SDLK_F2);
        step(12);

        game.key(SDLK_v);
        const auto emptyDiagram = captureView(display, game);
        game.key(SDLK_F1);
        const auto emptyList = captureView(display, game);
        game.key(SDLK_ESCAPE);
        game.click({240, 26});
        collect(82, 69);
        const auto tick = actors.ticks;
        step(1);
        if (game.screen != Screen::Schematic || actors.ticks != tick || actors.stats.vtecParts.count() != 1 ||
            !actors.stats.vtecParts.test(11) || captureView(display, game) == emptyDiagram)
            throw std::runtime_error("Power Couplings did not appear on the paused schematic");
        game.key(SDLK_F1);
        const auto ownedList = captureView(display, game);
        constexpr int couplingRow = 121 * ScreenWidth + 35;
        if (game.screen != Screen::ComponentList ||
            std::equal(emptyList.begin() + couplingRow, emptyList.begin() + couplingRow + 110, ownedList.begin() + couplingRow))
            throw std::runtime_error("Power Couplings did not change the component list");
        game.key(SDLK_ESCAPE);
        game.key(SDLK_RETURN);

        game.fire();
        saveGame(directory, file, "Uzi burst", game);
        auto saved = loadGame(file);
        auto &gear = saved.level->actors;
        if (gear.weapon.type != WeaponType::Uzi || gear.stats.weapons != actors.stats.weapons ||
            gear.stats.vtecParts != actors.stats.vtecParts || saved.level->walls != game.level->walls ||
            gear.stats.ammo[PlayerStats::Bullets] != bullets - 2 || gear.weapon.animation.currentStateIndex != EquippedWeapon::Firing)
            throw std::runtime_error("Save lost floor 2 equipment or the active Uzi burst");
        saved.level->update(saved.camera, ActorSystem::Tick, events);
        step(1);
        if (gear.stats.ammo[PlayerStats::Bullets] != bullets - 3 || actors.stats.ammo[PlayerStats::Bullets] != gear.stats.ammo[PlayerStats::Bullets])
            throw std::runtime_error("Releasing or loading interrupted the second Uzi round");
        step(4, true);
        step(2);
        if (actors.stats.ammo[PlayerStats::Bullets] != bullets - 7) throw std::runtime_error("Incorrect held Uzi fire rate");
        collect(46, 6);
        if (game.screen != Screen::Level || actors.stats.vtecParts.count() != 1 ||
            game.level->pickupAt(6 * game.level->width + 46) != Pickup::None)
            throw std::runtime_error("Duplicate V-Tec pickup reopened the schematic");
        fs::remove(file);
        game.newGame();
    }

    void checkAutofire(Game &game)
    {
        auto &actors = game.level->actors;
        actors.instances.clear();
        actors.stats.weapons.set();
        struct Mode { WeaponType type; int rounds, repeatTicks; bool toggle = false; };
        // Full trigger cycles from the retail weapon flags and muzzle animations. Zero requires release.
        constexpr Mode modes[] = {
            {WeaponType::Beretta, 1, 0}, {WeaponType::Uzi, 2, 2}, {WeaponType::M16, 1, 3}, {WeaponType::M16, 1, 0, true},
            {WeaponType::AK47, 1, 3}, {WeaponType::AK47, 1, 0, true}, {WeaponType::Spas, 1, 0}, {WeaponType::HK95, 4, 4},
            {WeaponType::M30, 1, 0}, {WeaponType::Vtec, 1, 2}, {WeaponType::Vtec, 1, 0, true}
        };
        for (const Mode &mode : modes)
        {
            for (const bool mouseFirst : {false, true})
            {
                if (actors.weapon.type != mode.type) actors.selectWeapon(mode.type);
                actors.stats.singleFire.reset();
                actors.stats.ammo[PlayerStats::Charge] = 1000;
                for (int i = 0; i < 16; ++i) game.updateLevel(ActorSystem::Tick);
                if (mode.toggle) game.key(SDLK_f);
                const auto &shots = actors.stats.accuracy[static_cast<size_t>(mode.type)].shots;
                const unsigned before = shots;
                const auto expectShots = [&](int expected) {
                    if (shots - before != static_cast<unsigned>(expected))
                        throw std::runtime_error(std::string("Incorrect trigger shot count for ") + actors.weapon.info().name);
                };
                GameplayInput input;
                const auto press = [&](bool mouse, bool down) {
                    if (mouse) input.mouseButton(game, down);
                    else input.handle(game, SDL_SCANCODE_LCTRL, down);
                };
                press(mouseFirst, true);
                const auto afterShortcutWindow = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                for (int tick = 0; tick <= 12; ++tick)
                {
                    if (tick == 6) // Hand off to the other control without releasing the shared trigger.
                    {
                        press(!mouseFirst, true);
                        press(mouseFirst, false);
                    }
                    const bool held = input.triggerHeld(game, afterShortcutWindow);
                    if (!held) throw std::runtime_error("Lost the held trigger");
                    if (tick > 0) game.updateLevel(ActorSystem::Tick, false, held);
                    if (mode.repeatTicks == 0) expectShots(1);
                    else
                    {
                        const int frame = tick % mode.repeatTicks;
                        expectShots((tick / mode.repeatTicks) * mode.rounds + std::min(frame + 1, mode.rounds));
                        const auto &anim = actors.weapon.animation;
                        if (anim.currentStateIndex != EquippedWeapon::Firing ||
                            MathUtils::getInterpolatedIndex(mode.repeatTicks, anim.progressPercent) != frame)
                            throw std::runtime_error(std::string("Skipped muzzle frame for ") + actors.weapon.info().name);
                    }
                }
                press(!mouseFirst, false);
                if (input.triggerHeld(game, afterShortcutWindow)) throw std::runtime_error("Trigger stuck after release");
                for (int i = 0; i < 12; ++i) game.updateLevel(ActorSystem::Tick);
                const int completed = mode.repeatTicks ? (1 + 12 / mode.repeatTicks) * mode.rounds : 1;
                expectShots(completed);
                press(mouseFirst, true);
                press(mouseFirst, false);
                for (int i = 0; i < 12; ++i) game.updateLevel(ActorSystem::Tick);
                expectShots(completed + mode.rounds);
            }
        }
        game.newGame();
    }

    void checkCheats(Display &display, const fs::path &directory)
    {
        auto session = std::make_unique<Game>(directory);
        Game &game = *session;
        game.startFloor = 4;
        game.newGame();
        if (game.level->number != 4 || game.level->blocksActor(static_cast<int>(game.camera.x), static_cast<int>(game.camera.y)))
            throw std::runtime_error("Retail @4 start did not place the player on an open cell");
        auto &actors = game.level->actors;
        auto &s = actors.stats;
        GameplayInput keys;
        const auto command = [&](SDL_Scancode digit, std::string_view expected) {
            keys.handle(game, SDL_SCANCODE_LCTRL, true);
            keys.handle(game, digit, true);
            keys.handle(game, digit, false);
            keys.handle(game, SDL_SCANCODE_LCTRL, false);
            if (game.hud.cheatNotice != expected)
                throw std::runtime_error("Unexpected cheat confirmation for " + std::string(SDL_GetScancodeName(digit)));
        };
        const auto floorScan = game.hud.notice;
        keys.handle(game, SDL_SCANCODE_R, true);
        keys.handle(game, SDL_SCANCODE_G, true);
        keys.handle(game, SDL_SCANCODE_K, true);
        command(SDL_SCANCODE_4, "");
        if (s.cheats.enabled || s.weapons.count() != 1) throw std::runtime_error("Incomplete chord unlocked cheats");
        keys.handle(game, SDL_SCANCODE_O, true);
        for (auto k : {SDL_SCANCODE_R, SDL_SCANCODE_G, SDL_SCANCODE_K, SDL_SCANCODE_O}) keys.handle(game, k, false);
        if (game.hud.cheatNotice != "CHEATS ENABLED (CTRL+1-5)" || game.hud.notice != floorScan)
            throw std::runtime_error("Unlocking cheats should confirm the shortcut and preserve the floor scan");
        game.hud.updateNotices(std::max(game.hud.noticeSeconds, game.hud.cheatNoticeSeconds));
        const auto before = captureView(display, game);
        command(SDL_SCANCODE_1, "FULL MAP ON");
        const auto map = captureView(display, game);
        const auto mapPixel = [&](int x, int y) { return map[(y + 1) * ScreenWidth + 318 - x]; };
        if (!s.cheats.fullMap || map[218] != Colors::Black.toRGBA() ||
            mapPixel(static_cast<int>(game.camera.x), static_cast<int>(game.camera.y)) != game.level->palette[14].toRGBA() ||
            mapPixel(51, 21) != game.level->palette[0xE4].toRGBA())
            throw std::runtime_error("Ctrl+1 did not draw the full map, player or access card");
        game.hud.updateNotices(1.0);
        if (captureView(display, game) != map) throw std::runtime_error("Cheat confirmation cleared too soon");
        game.hud.updateNotices(1.0);
        if (captureView(display, game) == map) throw std::runtime_error("Cheat confirmation was invisible on the full map");
        command(SDL_SCANCODE_1, "FULL MAP OFF");
        if (captureView(display, game) == before) throw std::runtime_error("Missing map-off confirmation");
        game.hud.updateNotices(game.hud.cheatNoticeSeconds);
        if (!game.hud.cheatNotice.empty() || captureView(display, game) != before)
            throw std::runtime_error("The map overlay or cheat confirmation stayed on screen");
        command(SDL_SCANCODE_1, "FULL MAP ON");
        command(SDL_SCANCODE_2, "UNLIMITED AMMO ON");
        command(SDL_SCANCODE_3, "INVULNERABILITY ON");
        command(SDL_SCANCODE_3, "INVULNERABILITY OFF");
        command(SDL_SCANCODE_3, "INVULNERABILITY ON");
        const auto ammo = s.ammo;
        command(SDL_SCANCODE_4, "ALL WEAPONS AVAILABLE");
        if (!s.cheats.unlimitedAmmo || !s.cheats.noDamage || !s.weapons.all() || s.vtecParts.any() || s.ammo != ammo)
            throw std::runtime_error("Incorrect retail cheat grants");
        const auto ready = [&]() {
            for (int i = 0; i < 20 && actors.weapon.animation.currentStateIndex != EquippedWeapon::Ready; ++i)
                game.updateLevel(ActorSystem::Tick);
        };
        for (size_t i = 0; i < Weapons.size(); ++i)
        {
            ready();
            game.key(static_cast<SDL_Keycode>(SDLK_F1 + i));
            ready();
            const auto view = captureView(display, game);
            game.fire();
            if (static_cast<size_t>(actors.weapon.type) != i || actors.weapon.animation.currentStateIndex != EquippedWeapon::Firing ||
                s.ammo != ammo || view == captureView(display, game))
                throw std::runtime_error(std::string("Granted weapon did not fire with unlimited ammo: ") + Weapons[i].name);
        }
        command(SDL_SCANCODE_2, "UNLIMITED AMMO OFF");
        ready();
        game.fire();
        if (s.ammo[PlayerStats::Charge] != 1000 - s.watts) throw std::runtime_error("PPC did not spend charge after Ctrl+2");
        const auto exit = [&]() {
            game.camera = {4.5, 42.8, std::numbers::pi / 2};
            game.movePlayer(0, 0);
            game.movePlayer(0.12, 0);
        };
        exit();
        if (game.level->number != 4 || game.hud.notice.text != "ACCESS CARD REQUIRED")
            throw std::runtime_error("Cheat check did not reach a locked stair");
        const int score = s.score;
        command(SDL_SCANCODE_5, "FLOOR ACCESS GRANTED");
        if (s.accessThrough != 4 || s.score != score) throw std::runtime_error("Ctrl+5 clearance or score mismatch");
        if (!game.hud.notice.text.empty()) throw std::runtime_error("The access-card warning stayed after Ctrl+5 granted access");
        const auto file = directory / "cheats";
        saveGame(directory, file, "Retail cheats", game);
        const auto saved = loadGame(file);
        const auto &p = saved.level->actors.stats;
        if (!saved.hud.cheatNotice.empty()) throw std::runtime_error("Loading replayed a previous cheat confirmation");
        if (!p.cheats.enabled || !p.cheats.fullMap || !p.cheats.noDamage || p.cheats.unlimitedAmmo ||
            !p.weapons.all() || p.accessThrough != 4 || p.ammo != s.ammo)
            throw std::runtime_error("Cheat settings and inventory did not survive a save");
        fs::remove(file);
        game.movePlayer(0.12, 0); // Keep pushing the stair that was locked when Ctrl+5 was pressed.
        if (game.level->number != 5 || game.level->actors.stats.accessThrough != 4 || !game.level->actors.stats.cheats.noDamage)
            throw std::runtime_error("Ctrl+5 did not open exactly the current floor gate");
    }

    void checkEnemy(Game &game, Display &display, ActorType type, const fs::path &saves)
    {
        auto &level = *game.level;
        auto &actors = level.actors;
        const auto it = std::find_if(actors.instances.begin(), actors.instances.end(), [type](const Actor &a) { return a.type == type; });
        if (it == actors.instances.end()) throw std::runtime_error("Missing retail enemy on floor " + std::to_string(level.number));
        Actor &enemy = *it;
        if (type == ActorType::Infiltrator) checkEnemyWaypoint(actors, enemy);
        // Isolate this encounter on a clear ten-cell approach in its own retail map.
        int run = 0, cell = 0;
        for (; cell < level.width * level.height; ++cell)
        {
            const int x = cell % level.width, y = cell / level.width;
            run = x >= 18 && !level.blocksActor(x, y) ? run + 1 : 0;
            if (run == 10) break;
        }
        if (run != 10) throw std::runtime_error("Missing test corridor");
        game.camera = {cell % level.width - 8.5, cell / level.width + 0.5, 0};
        for (Actor &other : actors.instances) other.position = {64, 64};
        enemy.position = {128 * (cell % level.width) + 64, 128 * (cell / level.width) + 64};
        const Int2 start = enemy.position;
        actors.random.srand(17);
        const int armor = actors.stats.totalArmor();
        for (int i = 0; i < 250 && actors.stats.totalArmor() == armor; ++i) game.updateLevel(ActorSystem::Tick);
        if (enemy.position == start || actors.stats.totalArmor() == armor ||
            game.hud.target != it - actors.instances.begin())
            throw std::runtime_error(std::string("Enemy did not approach, shoot and register in the scanner: ") + enemy.info().name);
        display.draw(game);

        const bool node = type == ActorType::MetaNode;
        actors.stats.cheats.enabled = true;
        actors.stats.cheats.noDamage = true; // Keep a stationary firing test alive through heat recharge.
        const auto ready = [&]() {
            for (int i = 0; i < 32 && actors.weapon.animation.currentStateIndex != EquippedWeapon::Ready; ++i)
                game.updateLevel(ActorSystem::Tick);
            if (actors.weapon.animation.currentStateIndex != EquippedWeapon::Ready) throw std::runtime_error("Weapon did not become ready");
        };
        if (node)
        {
            actors.stats.weapons.set(static_cast<int>(WeaponType::M30));
            actors.selectWeapon(WeaponType::M30);
            ready();
            actors.stats.grenade = 2;
            game.fire();
            if (enemy.health != enemy.maxHealth()) throw std::runtime_error("Grenades damaged the Meta-Node");
            ready();
        }
        actors.stats.weapons.set(static_cast<int>(WeaponType::Vtec));
        actors.selectWeapon(WeaponType::Vtec);
        ready();
        if (node)
        {
            actors.stats.watts = 200;
            actors.stats.vtecParts.reset(0);
            game.fire();
            actors.stats.vtecParts.set(0);
            if (enemy.health != enemy.maxHealth()) throw std::runtime_error("An unassembled PPC damaged the Meta-Node");
            ready();
            // Fire away from the target while cycling all four power settings.
            game.camera.angle += std::numbers::pi;
            int &heat = actors.stats.ammo[PlayerStats::Charge];
            for (const int watts : {50, 100, 150, 200})
            {
                game.key(SDLK_F8);
                const int before = heat;
                game.fire();
                if (actors.stats.watts != watts || heat != before - watts) throw std::runtime_error("Incorrect PPC heat draw");
                ready();
            }
            heat = 199;
            const auto &accuracy = actors.stats.accuracy[static_cast<int>(WeaponType::Vtec)];
            const auto shots = accuracy.shots;
            game.fire();
            game.updateLevel(ActorSystem::Tick);
            if (accuracy.shots != shots || heat != 210) throw std::runtime_error("Incorrect PPC heat recovery");
            game.camera.angle -= std::numbers::pi;
        }
        actors.stats.watts = 100;
        game.fire();
        if (enemy.health != enemy.maxHealth() - std::max(0, 100 - enemy.info().resistance))
            throw std::runtime_error("Incorrect retail ballistic resistance");
        if (type == ActorType::Infiltrator)
        {
            for (int i = 0; i < 8; ++i) game.updateLevel(ActorSystem::Tick);
            if (!enemy.exposed) throw std::runtime_error("The CSM-101 did not shed its disguise");
            ready();
            game.fire();
            for (int i = 0; i < 4; ++i) game.updateLevel(ActorSystem::Tick);
            if (enemy.pose != Actor::Down || actors.defeated.test(it - actors.instances.begin()))
                throw std::runtime_error("Knocked-down CSM-101 counted as a kill");
            const auto file = saves / "fallen-checkpoint";
            saveGame(saves, file, "Exposed Infiltrator", game);
            auto restored = loadGame(file);
            fs::remove(file);
            auto &savedLevel = *restored.level;
            auto &savedActors = savedLevel.actors;
            const int index = static_cast<int>(it - actors.instances.begin());
            auto &fallen = savedActors.instances[index];
            if (!fallen.exposed || fallen.pose != Actor::Down || fallen.health != enemy.health || fallen.regenTicks != enemy.regenTicks)
                throw std::runtime_error("Save lost the Infiltrator's recovery state");

            fallen.position = start; // Use the clear corridor for a finishing shot in the restored game.
            const auto aimAtHeight = [&](double distance, double height) {
                return Camera{start.x / double(ActorSystem::Units) - distance, start.y / double(ActorSystem::Units), 0.0,
                              std::atan2(height / ActorSystem::Units - 0.5, distance)};
            };
            // The prone frame tops out 14 map units above the floor. Its center column covers height 9.
            for (double distance : {0.25, 2.0})
            {
                if (savedActors.aim(savedLevel, aimAtHeight(distance, 9.0), true).actor != index ||
                    savedActors.aim(savedLevel, aimAtHeight(distance, 23.5), true).actor == index ||
                    savedActors.aim(savedLevel, aimAtHeight(distance, 64.0), true).actor == index ||
                    savedActors.aim(savedLevel, aimAtHeight(distance, 64.0), false).actor != index ||
                    savedActors.aim(savedLevel, aimAtHeight(distance, -2.0), true).actor == index)
                    throw std::runtime_error("Aim does not match the fallen Infiltrator at floor level");
            }
            savedActors.weapon.animation.setStateIndex(EquippedWeapon::Ready);
            savedActors.stats.ammo[PlayerStats::Charge] = savedActors.stats.watts;
            EncounterEvents events;
            savedActors.fire(savedLevel, aimAtHeight(0.25, 9.0), true, events);
            if (!savedActors.defeated.test(index)) throw std::runtime_error("Modern finishing shot missed the fallen Infiltrator");

            for (int i = 0; i < 250 && enemy.health < 0; ++i) game.updateLevel(ActorSystem::Tick);
            if (enemy.health < 0) throw std::runtime_error("CSM-101 did not regenerate");
        }
        actors.stats.watts = 200;
        for (int i = 0; i < 1600 && !actors.defeated.test(it - actors.instances.begin()); ++i)
            game.updateLevel(ActorSystem::Tick, false, true);
        if (!actors.defeated.test(it - actors.instances.begin()) || actors.stats.score < enemy.info().score)
            throw std::runtime_error(std::string("Could not destroy ") + enemy.info().name);
    }

    int checkClips(Game &game, Display &display, std::initializer_list<const char *> assets)
    {
        int played = 0;
        for (const char *asset : assets)
        {
            if (!Cinematic::isAvailable(asset)) continue;
            if (game.screen != Screen::Cinematic || std::string_view(game.cinematic->clipName()) != asset)
                throw std::runtime_error(std::string("Expected cinematic asset ") + asset);
            display.draw(game);
            while (game.cinematic->update(0.25, game.panel, game.audio)) {}
            game.nextClip();
            ++played;
        }
        if (game.screen == Screen::Cinematic)
            throw std::runtime_error(std::string("Unexpected cinematic asset ") + game.cinematic->clipName());
        return played;
    }

    void checkArboretumScenery(Game &game, Display &display)
    {
        auto &level = *game.level;
        const auto sceneryAt = [&](int x, int y) -> const Placement & {
            const auto it = std::find_if(level.placements.begin(), level.placements.end(), [&](const Placement &p) {
                return !p.floorLayer && p.x == x && p.y == y;
            });
            if (it == level.placements.end()) throw std::runtime_error("Missing Arboretum scenery");
            return *it;
        };
        // TREE02 has the twin trunks seen from (68,61). TREE05 is the tallest tree on this floor.
        const auto &palm = sceneryAt(72, 62);
        const auto &tallest = sceneryAt(64, 72);
        const auto top = [&](const Placement &p) {
            return p.elevation + level.sprites[level.scenerySprite(p.flat)].height * p.scale / ActorSystem::Units;
        };
        if (palm.scale != 4.0 || tallest.scale != 4.0 || top(palm) != 3.0 || top(tallest) != 4.3125)
            throw std::runtime_error("Arboretum trees lost their DOS size");

        const Camera savedCamera = game.camera;
        const bool savedCrosshair = game.showCrosshair;
        game.showCrosshair = false;
        const Int2 center = display.window.nativeToOriginal(display.window.getSceneViewRect().getCenter());
        const auto crownVisible = [&](const Placement &tree, double distance) {
            // Aim at opaque fronds 16 rows below the top of TREE02, above the room's two-cell ceiling.
            const double crown = top(tree) - 16.5 * tree.scale / ActorSystem::Units;
            game.camera = {tree.x + 0.5 - distance, tree.y + 0.5, 0.0, std::atan2(crown - 0.5, distance)};
            const auto withTree = captureView(display, game);
            auto &marker = level.walls[tree.y * level.width + tree.x];
            const auto savedMarker = marker;
            marker = 0;
            const auto withoutTree = captureView(display, game);
            marker = savedMarker;
            for (int y = center.y - 2; y <= center.y + 2; ++y)
                for (int x = center.x - 2; x <= center.x + 2; ++x)
                    if (withTree[y * ScreenWidth + x] != withoutTree[y * ScreenWidth + x]) return true;
            return false;
        };
        const bool openCrown = crownVisible(palm, 4.0);
        const bool behindWall = crownVisible(sceneryAt(62, 16), 8.0); // Full-height wall at (61,16).
        game.camera = savedCamera;
        game.showCrosshair = savedCrosshair;
        if (!openCrown) throw std::runtime_error("The ceiling clipped the Arboretum palm");
        if (behindWall) throw std::runtime_error("Arboretum foliage showed through a room divider");

        const auto width = [&](const Placement &p) { return level.sprites[level.scenerySprite(p.flat)].width * p.scale; };
        for (const Int2 cell : {Int2(71, 73), Int2(72, 73), Int2(71, 84), Int2(72, 84), Int2(61, 89), Int2(82, 89)})
        {
            if (!MathUtils::almostEqual(width(sceneryAt(cell.x, cell.y)), ActorSystem::Units))
                throw std::runtime_error("Arboretum fountain does not fit beside its neighbor");
        }
        if (width(sceneryAt(49, 90)) != 146.0) throw std::runtime_error("Isolated fountain lost its original size");

        const auto &basin = sceneryAt(71, 84);
        const auto hitsBasin = [&](double x) {
            const Camera camera{x, basin.y + 2.5, -std::numbers::pi / 2, std::atan2(-0.25, 2.0)};
            const int hit = level.actors.aim(level, camera, true).scenery;
            return hit >= 0 && &level.placements[hit] == &basin;
        };
        constexpr double margin = 4.0 / ActorSystem::Units;
        if (!hitsBasin(basin.x + margin) || hitsBasin(basin.x - margin))
            throw std::runtime_error("Fountain cover disagrees with the visible rim");
    }

    void checkCampaign(Game &game, Display &display, const fs::path &saves)
    {
        for (int d = 0; d < 3; ++d)
        {
            game.activate(static_cast<MainAction>(Easy + d));
            game.newGame();
            auto &a = game.level->actors;
            a.stats.health = 20;
            a.takeItem(Pickup::MedPack, 1);
            constexpr int health[] = {70, 45, 32};
            if (a.stats.health != health[d]) throw std::runtime_error("Difficulty did not change medical supplies");
        }
        game.activate(Normal);
        game.newGame();
        const auto descend = [&]() {
            const auto &level = *game.level;
            const int next = level.number + 1;
            for (int cell = 0; cell < level.width * level.height; ++cell)
            {
                const int x = cell % level.width, y = cell / level.width;
                if (level.stairDirection(x, y) != 1) continue;
                for (Int2 dir : {Int2(1,0), Int2(0,1), Int2(-1,0), Int2(0,-1)})
                {
                    if (level.blocksActor(x - dir.x, y - dir.y)) continue;
                    game.camera = {x + 0.5 - 0.7 * dir.x, y + 0.5 - 0.7 * dir.y, std::atan2(dir.y, dir.x)};
                    game.movePlayer(0, 0);
                    game.movePlayer(0.12, 0);
                    if (game.level->number == next) return;
                }
            }
            throw std::runtime_error("Could not descend to floor " + std::to_string(next));
        };
        constexpr int firstFloors[] = {1, 1, 8, 3, 16, 24, 32};
        int floorObjects = 0;
        for (int floor = 1; floor <= 32; ++floor)
        {
            auto &level = *game.level;
            auto &stats = level.actors.stats;
            floorObjects += static_cast<int>(std::count_if(level.placements.begin(), level.placements.end(),
                [](const Placement &p) { return p.floorLayer; }));
            if (floor == 9) checkArboretumScenery(game, display);
            if (floor == 5 || floor == 9)
            {
                // A coffee maker on a counter, and a medical pack drawn on a diagonal wall.
                const Int2 cell = floor == 5 ? Int2(69, 46) : Int2(58, 53);
                const auto prop = std::find_if(level.placements.begin(), level.placements.end(), [&](const Placement &p) {
                    return p.floorLayer && p.x == cell.x && p.y == cell.y;
                });
                if (prop == level.placements.end() || prop->elevation != (floor == 5 ? 0.38 : 0.0) ||
                    (floor == 9 && (level.blocksSight(cell.x, cell.y) || prop->flat != level.itemFlats[static_cast<int>(Pickup::MedPack)] ||
                                    level.pickupAt(cell.y * level.width + cell.x) != Pickup::None)))
                    throw std::runtime_error("Incorrect floor-layer object on floor " + std::to_string(floor));
            }
            if (!stats.vtecParts.all())
            {
                const bool present = (floor >= 2 && floor <= 8) || (floor >= 13 && floor <= 15);
                const char *notice = present ? "NEUROSCAN: INDICATES AT LEAST ONE VTEC PART" : "NEUROSCAN: NO VTEC PARTS DETECTED";
                if (game.hud.notice.text != notice) throw std::runtime_error("Incorrect NeuroScan on floor " + std::to_string(floor));
            }
            for (int cell = 0; cell < level.width * level.height; ++cell)
            {
                const Pickup pickup = level.pickupAt(cell);
                if (!isVtecPart(pickup) && pickup != Pickup::AccessCard) continue;
                game.camera = {cell % level.width + 0.5, cell / level.width + 0.5, 0};
                const auto before = stats.vtecParts;
                game.movePlayer(0, 0);
                if (before == stats.vtecParts) continue;
                if (stats.vtecParts.all())
                {
                    checkClips(game, display, {"vtec.flc"});
                    if (!stats.weapons.test(static_cast<int>(WeaponType::Vtec))) throw std::runtime_error("PPC assembly failed");
                }
                else if (game.screen != Screen::Schematic) throw std::runtime_error("Missing component schematic");
                if (game.screen == Screen::Schematic) game.key(SDLK_RETURN);
            }
            for (int type = 2; type < static_cast<int>(Enemies.size()); ++type)
            {
                if (firstFloors[type] != floor) continue;
                if (floor == 32 && !stats.vtecParts.all()) throw std::runtime_error("Missing retail V-Tec components");
                const auto collected = stats;
                const auto equipped = level.actors.weapon;
                checkEnemy(game, display, static_cast<ActorType>(type), saves);
                if (floor != 32)
                {
                    stats = collected;
                    level.actors.weapon = equipped;
                }
            }
            if (floor < 32) descend();
        }
        if (floorObjects != 164) throw std::runtime_error("Incorrect retail floor-layer placement count");
        const auto file = saves / "victory-checkpoint";
        saveGame(saves, file, "Meta-Node destroyed", game);
        static_cast<GameSession &>(game) = loadGame(file);
        fs::remove(file);
        game.enterLevel();
        for (int i = 0; i < 7; ++i) game.updateLevel(ActorSystem::Tick);
        const int clips = checkClips(game, display, {"metdeath.flc", "runelev.flc", "seq.flc", "getcar.flc", "ctest.flc",
                                                      "tunnel.flc", "cybor.flc", "endflc.flc", "handwin.flc"});
        if (game.screen != Screen::Victory) throw std::runtime_error("Missing victory score screen");
        display.draw(game);
        game.key(SDLK_RETURN);
        if (game.screen != Screen::MainMenu) throw std::runtime_error("Could not leave the ending");
        std::cout << "All 14 V-Tec parts, five late-game encounters and victory verified (" << clips << " ending clips)\n";
        game.level->actors.stats.cheats = {};
        game.newGame();
        game.level->actors.stats.health = 0;
        game.updateLevel(ActorSystem::Tick);
        const int defeat = checkClips(game, display, {"pcdeath.flc", "DEATHTX1.IMG", "nuke1.flc", "nuke2.flc",
                                                       "nukted.flc", "DEATHTX2.IMG", "nukt800.flc"});
        if (game.screen != Screen::MainMenu) throw std::runtime_error("Could not leave the defeat sequence");
        std::cout << "Defeat verified (" << defeat << " scenes)\n";
        game.newGame();
    }

    std::vector<uint32_t> checkDemoOpening(Game &game, Display &display)
    {
        game.running = true;
        game.playCinematic(Cinematic::Logos);
        checkClips(game, display, {"BSPRSNTS.IMG"});
        if (game.screen != Screen::DemoMessage) throw std::runtime_error("Missing demo title card");
        game.key(SDLK_SPACE);
        if (!std::ranges::equal(captureView(display, game), game.menu))
            throw std::runtime_error("Demo menu differs from its original artwork");
        game.key(SDLK_l);
        if (game.screen != Screen::DemoMessage) throw std::runtime_error("Demo opened the retail save slots");
        display.draw(game);
        game.key(SDLK_RETURN);
        game.key(SDLK_n);
        if (game.screen != Screen::Level || !game.level) throw std::runtime_error("Demo did not enter its level");
        auto &level = *game.level;
        auto &actors = level.actors;
        if (level.number != 4 || game.camera.x != 83.5 || game.camera.y != 12.5 ||
            actors.instances.size() != 157 || actors.stats.weapons.to_ulong() != 0x13 ||
            actors.stats.vtecParts.to_ulong() != 0x810 || actors.stats.ammo[PlayerStats::Bullets] != 300 ||
            actors.stats.ammo[PlayerStats::Shells] != 150)
            throw std::runtime_error("Incorrect demo starting position, enemies or equipment");
        const auto opening = captureView(display, game);
        for (const SDL_Keycode key : {SDLK_F2, SDLK_F5})
        {
            for (int i = 0; i < 16; ++i) actors.weapon.update();
            game.key(key);
            for (int i = 0; i < 16; ++i) actors.weapon.update();
            if (static_cast<int>(actors.weapon.type) != key - SDLK_F1) throw std::runtime_error("Demo weapon switch failed");
            const auto ammo = actors.stats.ammoType(actors.weapon.type);
            const int before = actors.stats.ammo[ammo];
            game.fire();
            if (actors.stats.ammo[ammo] != before - 1) throw std::runtime_error("Demo weapon did not fire");
            display.draw(game);
        }
        game.camera = {55.5, 59.5, 0.0};
        game.movePlayer(0, 0);
        if (game.screen != Screen::Schematic || !actors.stats.vtecParts.test(3))
            throw std::runtime_error("Demo V-Tec pickup did not open the schematic");
        display.draw(game);
        game.key(SDLK_ESCAPE);
        actors.stats.health = 0;
        game.updateLevel(0.0);
        checkClips(game, display, {"pcdeath.flc", "BOXFRONT.IMG", "COMING.IMG"});
        if (game.running) throw std::runtime_error("Demo exit sequence did not finish");
        return opening;
    }

    std::vector<uint32_t> checkOpening(Game &game, bool vulkan, const fs::path &saves)
    {
        // Exercise the build's default when checking its preferred renderer.
        const auto mode = vulkan == ModernModeAvailable ? std::nullopt : std::optional(vulkan);
        Display display(mode, true);
        const bool vulkanWindow = (display.window.additionalFlags & SDL_WINDOW_VULKAN) != 0;
        if (vulkanWindow != vulkan || display.modernInterface != vulkan)
            throw std::runtime_error("Opening selected the wrong renderer or interface mode");
        game.setInterfaceDefaults(display.modernInterface);
        const bool initialCrosshair = game.showCrosshair;
        if (initialCrosshair != display.modernInterface)
            throw std::runtime_error("Unexpected default crosshair visibility for the interface mode");
        if (game.edition == Edition::Demo) return checkDemoOpening(game, display);
        game.playCinematic(Cinematic::Logos);
        const int intro = checkClips(game, display, {"logo1.flc", "logo2.flc", "pan_down.flc", "away.flc", "bomb.flc",
            "skynet.flc", "rentry.flc", "timedis.flc", "INTXT01.IMG", "INTXT02.IMG", "desert.flc", "hand.flc",
            "INTXT06.IMG", "INTXT07.IMG", "INTXT08.IMG", "cheyenne.flc", "morph.flc"});
        if (game.screen != Screen::MainMenu) throw std::runtime_error("Intro did not reach the main menu");
        const auto screenshots = saves / "screenshots";
        const auto menu = captureView(display, game, screenshots);
        size_t menuMatches = 0;
        for (size_t i = 0; i < menu.size(); ++i)
        {
            menuMatches += menu[i] == game.menu[i];
        }
        // The selected difficulty has an outline over the original artwork.
        if (menuMatches < menu.size() * 99 / 100)
        {
            throw std::runtime_error("Menu differs from the retail artwork");
        }

        const Rect button = display.window.originalToNative(MainButtons[NewGame].bounds);
        game.click(display.window.nativeToOriginal(button.getCenter()));
        const int briefing = checkClips(game, display, {"INTXT03.IMG", "INTXT04.IMG", "INTXT05.IMG"});
        if (game.screen != Screen::Level) throw std::runtime_error("Briefing did not start the level");
        std::cout << "Opening verified (" << intro << " intro scenes, " << briefing << " briefing cards)\n";
        auto opening = captureView(display, game, screenshots);
        // These rows show only the 3D world, even with the retail HUD enabled.
        const auto world = opening.begin() + 50 * ScreenWidth;
        if (std::all_of(world, world + 40 * ScreenWidth, [&](uint32_t color) { return color == *world; }))
        {
            throw std::runtime_error("Opening view contains only one color");
        }
        const auto &palette = game.level->palette;
        if (opening[180 * ScreenWidth + 4] != palette[2].toRGBA() ||
            opening[180 * ScreenWidth + 8] != palette[1].toRGBA() ||
            opening[147 * ScreenWidth + 283] != palette[14].toRGBA())
        {
            throw std::runtime_error("Opening HUD lacks the retail health, armor or map marker");
        }

        auto bindings = defaultControls();
        bindings.assignKey(bindings.code("crosshair"), 0, {"p"});
        GameplayInput rebound(bindings);
        rebound.handle(game, SDL_SCANCODE_I, true);
        rebound.handle(game, SDL_SCANCODE_I, false);
        if (game.showCrosshair != initialCrosshair) throw std::runtime_error("Old crosshair binding is still active");
        rebound.handle(game, SDL_SCANCODE_P, true);
        rebound.handle(game, SDL_SCANCODE_P, false);
        const auto toggledCrosshair = captureView(display, game);
        rebound.handle(game, SDL_SCANCODE_P, true);
        rebound.handle(game, SDL_SCANCODE_P, false);
        int marks = 0;
        for (int i = 0; i < ScreenWidth * ScreenHeight; ++i)
        {
            if (toggledCrosshair[i] == opening[i]) continue;
            if (std::abs(i % ScreenWidth - ScreenWidth / 2) > 4 || std::abs(i / ScreenWidth - ScreenHeight / 2) > 4)
                throw std::runtime_error("Crosshair drew outside the center of the view");
            ++marks;
        }
        if (marks == 0 || captureView(display, game) != opening)
            throw std::runtime_error("Rebound key did not toggle and restore the crosshair");

        game.key(SDLK_h);
        const bool hintChanged = captureView(display, game) != opening;
        game.key(SDLK_h);
        if (hintChanged != vulkan || captureView(display, game) != opening)
            throw std::runtime_error("H did not toggle the modern objective hint correctly");

        checkOpeningOrientation(game, display, opening);
        checkLighting(game, display, opening);
        if (vulkan)
        {
            SDL_Rect desktop{};
            const int monitor = SDL_GetWindowDisplayIndex(display.window.window);
            const bool hasDesktop = monitor >= 0 && SDL_GetDisplayBounds(monitor, &desktop) == 0 &&
                                    desktop.w > 0 && desktop.h > 0;
            const double sweep = hasDesktop ? 0.1 * std::min(desktop.w, desktop.h) : 35.0;
            display.mouseLook(game.camera, {sweep, 0});
            const auto turned = captureView(display, game);
            display.mouseLook(game.camera, {0, -sweep});
            if (opening == turned || turned == captureView(display, game) || game.camera.angle >= 0.0 ||
                game.camera.pitch <= 0.0)
            {
                throw std::runtime_error("Vulkan view did not respond to horizontal and vertical mouselook");
            }
            if (hasDesktop)
            {
                const double yaw = MathUtils::degToRad(-10.0 * display.options.getInput_HorizontalSensitivity());
                const double pitch = MathUtils::degToRad(10.0 * display.options.getInput_VerticalSensitivity());
                if (!MathUtils::almostEqual(game.camera.angle, yaw) || !MathUtils::almostEqual(game.camera.pitch, pitch))
                    throw std::runtime_error("Windowed mouselook did not match fullscreen sensitivity");
            }
        }

        // The Seeker in the room south of the entrance has a clear approach from the east.
        auto &actors = game.level->actors.instances;
        const auto skimmers = std::count_if(actors.begin(), actors.end(), [](const Actor &actor) {
            return actor.type == ActorType::Skimmer;
        });
        const auto seeker = std::find_if(actors.begin(), actors.end(), [](const Actor &actor) {
            return actor.type == ActorType::Seeker && actor.position == Int2(17 * 128 + 64, 36 * 128 + 64);
        });
        if (skimmers != 49 || actors.size() - skimmers != 51 || seeker == actors.end())
        {
            throw std::runtime_error("Ground Level enemy placements differ from the retail map");
        }
        game.camera = {19.5, 36.5, std::numbers::pi, -0.17};
        const Int2 spawn = seeker->position;
        game.updateLevel(ActorSystem::Tick);
        const auto approaching = captureView(display, game);
        if (game.hud.target != seeker - actors.begin() || approaching[160 * ScreenWidth + 254] != palette[4].toRGBA())
        {
            throw std::runtime_error("Aiming at the Seeker did not show its target health bar");
        }
        seeker->active = false;
        const auto room = captureView(display, game);
        seeker->active = true;
        game.updateLevel(ActorSystem::Tick);
        if (!seeker->seesPlayer || seeker->position == spawn || room == approaching ||
            approaching == captureView(display, game))
        {
            throw std::runtime_error("The Seeker did not appear and pursue a stationary player");
        }
        checkDoor(game, display, {19, 28}, ArenaDoorType::Swinging);
        checkDoor(game, display, {14, 34}, ArenaDoorType::Sliding);
        checkLevelInteractions(game, display);
        checkSavedGames(game, display, saves);
        checkShotImpacts();
        checkScenery(game, display, saves);
        checkFloorTwoEquipment(game, display, saves);
        checkAutofire(game);
        checkCheats(display, saves);
        checkCampaign(game, display, saves);
        return opening;
    }

    void checkRenderers(Game &game, bool modern, const fs::path &saves)
    {
        if (!modern)
        {
            SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
        }
        const auto software = checkOpening(game, false, saves);
        if (modern)
        {
            const auto gpu = checkOpening(game, true, saves);
            constexpr uint32_t rgb = Color(255, 255, 255, 0).toRGBA();
            size_t matches = 0;
            for (size_t i = 0; i < gpu.size(); ++i)
            {
                matches += ((gpu[i] ^ software[i]) & rgb) == 0;
            }
            // High-DPI Vulkan pixels and scaled classic pixels sample slightly different positions.
            const size_t percent = matches * 100 / gpu.size();
            if (percent < 75)
            {
                throw std::runtime_error("Vulkan opening differs from the software renderer (" +
                                         std::to_string(percent) + "% match)");
            }
            std::cout << "Vulkan and software opening verified (" << percent
                      << "% reference pixels match)\n";
        }
    }

    void checkEncounterMusic(int floor, bool mt32)
    {
        auto &device = MidiDevice::get();
        auto score = device.open(explorationMusic(floor));
        // Munt models hardware pitch-timer jitter. Only the FM synth has sample-identical reference streams.
        auto walk = mt32 ? nullptr : device.open(explorationMusic(floor));
        auto combat = mt32 ? nullptr : device.open("COMBAT_1");
        if (!score || (!mt32 && (!walk || !combat))) throw std::runtime_error("Missing encounter music");
        for (auto *song : {score.get(), walk.get(), combat.get()})
            if (song) song->setLoop(true);

        using Tick = std::array<int16_t, 800>; // One 120 Hz XMIDI tick at 48 kHz, stereo.
        const auto readTick = [](MidiSong &song) {
            Tick pcm;
            if (song.read(reinterpret_cast<char *>(pcm.data()), pcm.size() / 2) != pcm.size() / 2)
                throw std::runtime_error("Encounter music stopped early");
            return pcm;
        };
        Tick playing{}, paused{};
        int tick = 0;
        const int nextBar = floor == 4 ? 282 : 254; // WALK_4 and WALK_1 have different tempos.
        for (; tick < nextBar + 6; ++tick)
        {
            if (tick == 90) setCombatMusic(score.get(), 1);
            if (tick == 91) setCombatMusic(score.get(), 0);
            if (walk) paused = readTick(*walk);
            const bool inCombat = currentMusicCue(score.get()) == 1;
            playing = readTick(*score);
            if (inCombat) break;
            if (walk && playing != paused) throw std::runtime_error("Exploration music diverged before combat");
        }
        if (std::abs(tick - nextBar) > 2 || (combat && playing != readTick(*combat)))
            throw std::runtime_error("Combat did not start on the walking bar line");

        for (tick = 1; tick < 6980; ++tick)
        {
            if (tick == 3000) setCombatMusic(score.get(), 2);
            if (tick == 3300) setCombatMusic(score.get(), 0); // After the first CC119 at tick 3277.
            const bool walkingAgain = currentMusicCue(score.get()) == 0;
            playing = readTick(*score);
            if (walkingAgain) break;
            if (combat && playing != readTick(*combat)) throw std::runtime_error("Combat music diverged before its return marker");
        }
        // COMBAT_1 loops from tick 3494 to 14. The second marker authorizes the return.
        if (std::abs(tick - 6974) > 2 || (walk && playing != paused))
            throw std::runtime_error("Combat music missed its return marker");
        for (int i = 0; walk && i < 120; ++i)
            if (readTick(*score) != readTick(*walk))
                throw std::runtime_error("Exploration music lost its position during combat");
    }

    void checkAudio(int floor, bool mt32)
    {
        auto &vfs = VFS::Manager::get();
        const std::string ext = mt32 ? ".XMI" : ".XFM";
        const auto cues = vfs.listFilesWithExtension(mt32 ? "xmi" : "xfm");
        const auto effects = vfs.listFilesWithExtension("voc");
        if (!vfs.exists(("INTRO" + ext).c_str()) || !vfs.exists((explorationMusic(floor) + ext).c_str()) || !vfs.exists("CLICK.VOC"))
        {
            throw std::runtime_error("Missing retail menu or opening-level audio");
        }
        for (const std::string &name : cues)
        {
            auto song = MidiDevice::get().open(name);
            std::array<int16_t, 4096> samples;
            bool audible = false;
            // Some cues start with a rest. Check up to four seconds of stereo output.
            int rate = 0;
            if (song)
            {
                song->getFormat(&rate);
            }
            for (int frames = 0; frames < 4 * rate && !audible;)
            {
                const int count = static_cast<int>(song->read(reinterpret_cast<char *>(samples.data()), samples.size() / 2));
                if (count == 0)
                {
                    break;
                }
                const auto [low, high] = std::minmax_element(samples.begin(), samples.begin() + 2 * count);
                audible = (*high - *low) > 32;
                frames += count;
            }
            if (!audible)
            {
                throw std::runtime_error("Could not render audible music from " + name);
            }
        }
        checkEncounterMusic(floor, mt32);
        for (const std::string &name : effects)
        {
            VOCFile effect;
            if (!effect.init(name.c_str()))
            {
                throw std::runtime_error("Could not decode " + name);
            }
        }
        std::cout << "Audio verified (" << cues.size() << (mt32 ? " MT-32" : " FM") << " cues, " << effects.size() << " sound effects)\n";
    }

    uint32_t layerHash(const std::vector<uint16_t> &words)
    {
        uint32_t hash = 2166136261u;
        for (const uint16_t word : words)
        {
            hash = (hash ^ (word & 255)) * 16777619u;
            hash = (hash ^ (word >> 8)) * 16777619u;
        }
        return hash;
    }

    uint32_t menuHash(const Frame &menu)
    {
        uint32_t hash = 2166136261u;
        for (const std::byte value : std::as_bytes(std::span(menu)))
        {
            hash = (hash ^ std::to_integer<uint8_t>(value)) * 16777619u;
        }
        return hash;
    }

    struct SaveCheckDirectory
    {
        fs::path path;
        SaveCheckDirectory()
        {
            auto id = std::chrono::steady_clock::now().time_since_epoch().count();
            do
            {
                path = fs::temp_directory_path() / ("opentrarena-save-check-" + std::to_string(id++));
            } while (!fs::create_directory(path));
        }
        ~SaveCheckDirectory()
        {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    };
} // namespace

int main(int argc, char **argv)
{
    try
    {
        fs::path path, saves;
        std::optional<fs::path> romDirectory;
        std::optional<bool> modern, useMt32;
        std::optional<std::string_view> soundDevice;
        std::optional<int> startFloor;
        bool check = false, unlockCheats = false;
        bool launcher = launchSettings != nullptr;
        auto windowMode = RenderWindowMode::Window;
        const std::string usage = std::string("Usage: rampage ") + (launcher ? "[--launcher | --play]" : "[--play]") +
            " [--classic | --modern] [--fullscreen] [--music adlib|mt32] [--sound digital|off] [--mt32-roms DIR] [--cheats] [--check] [--saves-dir DIR] [@N] [game data directory]";
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view arg(argv[i]);
            const auto value = [&](std::string_view option) -> std::string_view {
                if (arg.size() > option.size() + 1) return arg.substr(option.size() + 1);
                if (arg == option && i + 1 < argc && !std::string_view(argv[i + 1]).starts_with("--")) return argv[++i];
                throw std::runtime_error(std::string(option) + " needs a value");
            };
            if (arg == "--launcher") launcher = true;
            else if (arg == "--play") launcher = false;
            else if (arg == "--check")
            {
                check = true;
            }
            else if (arg == "--classic" || arg == "--modern")
            {
                modern = arg == "--modern";
            }
            else if (arg == "--fullscreen")
            {
                windowMode = RenderWindowMode::BorderlessFullscreen;
            }
            else if (arg == "--cheats")
            {
                unlockCheats = true;
            }
            else if (arg == "--music" || arg.starts_with("--music="))
            {
                const auto device = value("--music");
                if (device != "adlib" && device != "mt32") throw std::runtime_error("--music expects adlib or mt32");
                useMt32 = device == "mt32";
            }
            else if (arg == "--sound" || arg.starts_with("--sound="))
            {
                const auto device = value("--sound");
                if (device != "digital" && device != "off") throw std::runtime_error("--sound expects digital or off");
                soundDevice = device;
            }
            else if (arg == "--mt32-roms" || arg.starts_with("--mt32-roms="))
            {
                const auto dir = value("--mt32-roms");
                if (dir.empty()) throw std::runtime_error("--mt32-roms needs a directory");
                romDirectory = fs::absolute(std::u8string(dir.begin(), dir.end()));
            }
            else if (arg == "--saves-dir")
            {
                if (++i == argc || std::string_view(argv[i]).starts_with("--"))
                    throw std::runtime_error("--saves-dir needs a directory");
                saves = argv[i];
            }
            else if (arg == "--help")
            {
                std::cout << usage << "\n";
                if (launchSettings)
                    std::cout << "  --launcher  Open the launcher and control editor (default).\n";
                std::cout << "  --play     Start the game directly.\n"
                             "  --classic  Use 4:3 software rendering and keyboard turning.\n"
                             "  --modern   Use widescreen Vulkan rendering, mouselook and the objective arrow (default in Vulkan builds).\n"
                             "  --fullscreen   Start in borderless fullscreen at the desktop resolution.\n"
                             "  --music adlib|mt32   Select the music device.\n"
                             "  --sound digital|off  Play the original digital sound effects (default), or turn effects off.\n"
                             "  --mt32-roms DIR      Use MT-32 or CM-32L ROMs from this folder (selects MT-32 by default).\n"
                             "  --cheats   Unlock the Ctrl+1 through Ctrl+5 shortcuts in new and loaded games.\n"
                             "  --check    Verify game data and gameplay headlessly. Add --modern to also check Vulkan.\n"
                             "  @N         Start on floor N (retail 1 through 32, demo 4).\n"
                             "  --saves-dir DIR   Store saved games in this directory.\n"
                             "  Omit the data directory to search the working and executable directories, mounted discs, and game libraries.\n";
                return 0;
            }
            else if (arg.starts_with("@"))
            {
                int n;
                const char *end = arg.data() + arg.size();
                const auto parsed = std::from_chars(arg.data() + 1, end, n);
                if (parsed.ec != std::errc{} || parsed.ptr != end) throw std::runtime_error("@N needs a floor number");
                startFloor = n;
            }
            else if (path.empty() && !arg.starts_with("-"))
            {
                path = std::u8string(arg.begin(), arg.end());
            }
            else
            {
                throw std::runtime_error(usage);
            }
        }
        auto bindings = defaultControls();
        fs::path file;
        if (!check || (useMt32.value_or(false) && !romDirectory))
        {
            file = sdl2re::preferenceFile("OpenTRArena", "controls");
            bindings.load(file);
        }
        if (modern.has_value() && ModernModeAvailable) bindings.flags["modern"] = *modern;
        if (romDirectory) bindings.mt32Roms = *romDirectory;
        if (useMt32 || romDirectory) bindings.flags["mt32"] = useMt32.value_or(true);
        if (soundDevice) bindings.soundDevice = *soundDevice;
        if (!check && launcher)
        {
            if (!launchSettings)
                throw std::runtime_error("Build the control editor with 'make modern-gui' and run rampage-gui");
            bool fullscreen = windowMode == RenderWindowMode::BorderlessFullscreen;
            if (!launchSettings(bindings, file, path, fullscreen)) return EXIT_SUCCESS;
            windowMode = fullscreen ? RenderWindowMode::BorderlessFullscreen : RenderWindowMode::Window;
        }
        const auto data = findGameData(path);
        VFS::Manager::get().initialize(data.directory);
        if (data.edition == Edition::Demo && startFloor)
        {
            if (*startFloor != 4) throw std::runtime_error("The demo only contains floor 4");
            startFloor.reset(); // Use the demo's authored spawn.
        }
        else if (startFloor)
        {
            startFloor = 1 + ((static_cast<unsigned>(*startFloor) - 1) & 31); // Retail 38ed.
        }
        std::optional<SaveCheckDirectory> scratch;
        if (check) saves = scratch.emplace().path;
        else if (saves.empty() && data.edition == Edition::Retail)
        {
            std::unique_ptr<char, decltype(&SDL_free)> pref(SDL_GetPrefPath("OpenTRArena", "saves"), SDL_free);
            if (!pref) throw std::runtime_error(std::string("Cannot locate the save directory: ") + SDL_GetError());
            saves = pref.get();
        }
        auto game = std::make_unique<Game>(saves, unlockCheats, data.edition);
        std::shared_ptr<const sdl2re::Mt32Roms> roms;
        if (bindings.flags["mt32"])
        {
            auto detected = std::make_shared<sdl2re::Mt32Roms>(sdl2re::Mt32Roms::scan(bindings.mt32Roms));
            if (detected->ready() && detected->open(MusicDevice::SampleRate)) roms = std::move(detected);
            else
            {
                const std::string reason = detected->ready() ? "Could not initialize the Roland synthesizer." : detected->detail;
                if (check) throw std::runtime_error(reason);
                std::cerr << "MT-32: " << reason << " Using AdLib.\n";
            }
        }
        MusicDevice::init(roms);
        if (check)
        {
            checkAudio(data.edition == Edition::Demo ? 4 : 1, roms != nullptr);
            checkSkimmerShots(data.edition);
            checkInfiltratorEncounter(data.edition);
            if (data.edition == Edition::Retail) checkLevelEightTables();
            checkRenderers(*game, modern.value_or(false), saves);
            if (data.edition == Edition::Demo)
                std::cout << "Demo menu, equipment, V-Tec pickup and exit verified\n";
            else
            {
                std::cout << "Save, resume, overwrite, delete and damaged-file recovery verified\n";
                std::cout << "Floor 2 Uzi, V-Tec schematic and saved equipment verified\n";
                std::cout << "Ctrl and left mouse verified for all eight weapons and firing modes\n";
                std::cout << "Retail cheat chords, full map, eight weapons, access and saved flags verified\n";
            }
            const auto &l = *game->level;
            std::cout << l.name << " | " << l.info << " | " << l.width << "x" << l.height << " | spawn " << l.startX
                      << "," << l.startY << " | " << l.placements.size() << " flats | " << l.actors.instances.size() << " enemies"
                      << " | FLOR " << std::hex << layerHash(l.floors) << " MAP1 " << layerHash(l.walls) << " MENU "
                      << menuHash(game->menu) << "\n";
            if (startFloor)
            {
                game->startFloor = startFloor;
                game->newGame();
                std::cout << std::dec << "@" << *startFloor << " | " << game->level->name << " | spawn "
                          << game->camera.x << "," << game->camera.y << "\n";
            }
        }
        else
        {
            if (const auto mode = bindings.flags.find("modern"); ModernModeAvailable && mode != bindings.flags.end())
                modern = mode->second;
            game->startFloor = startFloor;
            play(*game, modern, windowMode, bindings);
        }
        SDL_Quit();
        return EXIT_SUCCESS;
    }
    catch (const std::exception &error)
    {
        std::cerr << "Rampage: " << error.what() << "\n";
        SDL_Quit();
        return EXIT_FAILURE;
    }
}
