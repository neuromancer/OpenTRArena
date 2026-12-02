#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>

#include "SDL.h"
#include "GameplayHud.h"
#include "LevelRenderer.h"
#include "Music.h"
#include "../Assets/IMGFile.h"
#include "../Assets/VOCFile.h"
#include "../Audio/AudioManager.h"
#include "../Game/Options.h"
#include "../Rendering/RenderBackendType.h"
#include "../Rendering/RenderCamera.h"
#include "../Rendering/RenderDrawCommand.h"
#include "../Rendering/Renderer.h"
#include "../UI/Surface.h"
#include "../UI/UiDrawCommand.h"
#include "components/vfs/manager.hpp"

namespace
{
    using namespace Rampage;
    namespace fs = std::filesystem;
    enum class Screen
    {
        MainMenu,
        Setup,
        Slots,
        Level
    };

    Frame loadMenu(const char *name)
    {
        IMGFile img;
        if (!img.init(name) || img.getWidth() != ScreenWidth || img.getHeight() != ScreenHeight || !img.getPalette())
        {
            throw std::runtime_error(std::string("Invalid retail menu ") + name);
        }
        Frame frame;
        std::transform(img.getPixels(), img.getPixels() + frame.size(), frame.begin(), [&](uint8_t i) {
            Color color = (*img.getPalette())[i];
            color.a = 255;
            return color.toRGBA();
        });
        return frame;
    }

    bool inside(int x, int y, const SDL_Rect &r)
    {
        return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
    }

    // Setup control records and Miles volume table from the retail executable.
    constexpr int VolumeSteps[] = {13, 25, 38, 51, 64, 76, 89, 102, 114, 120};
    constexpr double DefaultMusicVolume = 89.0 / 127.0, DefaultSoundVolume = 120.0 / 127.0;
    struct VolumeControl
    {
        int toggleY, stepsY;
        double volume;
        bool enabled = true;

        double gain() const { return enabled ? volume : 0.0; }

        void load(double gain)
        {
            enabled = gain > 0.0;
            if (enabled)
            {
                volume = gain;
            }
        }

        bool click(int x, int y)
        {
            if (inside(x, y, {11, toggleY - 2, 67, 9}))
            {
                enabled = !enabled;
                return true;
            }
            for (int i = 0; i < std::size(VolumeSteps); ++i)
            {
                if (inside(x, y, {85 + 12 * i, stepsY - 1, 8, 7}))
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
            if (enabled)
            {
                light(13, toggleY);
                for (int i = 0; i < std::size(VolumeSteps) && VolumeSteps[i] <= std::lround(127.0 * volume); ++i)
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
        SDL_Rect bounds;
        SDL_Keycode key;
    };
    // The seven 100-byte main-menu control records start at retail module offset 0x15050.
    constexpr MenuButton MainButtons[] = {{{5, 40, 94, 16}, SDLK_n},   {{5, 65, 94, 16}, SDLK_l},
                                          {{5, 90, 94, 16}, SDLK_s},   {{221, 178, 94, 16}, SDLK_ESCAPE},
                                          {{255, 97, 61, 20}, SDLK_e}, {{255, 117, 61, 20}, SDLK_o},
                                          {{255, 137, 61, 20}, SDLK_h}};

    struct Game
    {
        AudioManager audio;
        VolumeControl music{159, 179, DefaultMusicVolume}, sound{169, 190, DefaultSoundVolume};
        int volumeRevision = 0;
        Frame menu = loadMenu("MAINMENU.MNU");
        Frame setup = loadMenu("SETUP.MNU");
        Frame slots = loadMenu("LOADSAVE.MNU");
        std::optional<Level> level;
        uint64_t levelGeneration = 0;
        Camera camera{};
        HudState hud;
        Screen screen = Screen::MainMenu, returnFromSetup = Screen::MainMenu, returnFromSlots = Screen::MainMenu;
        int difficulty = Normal;
        bool running = true, freeLook = false;
        std::string message;

        void newGame()
        {
            level = loadOpeningLevel();
            ++levelGeneration;
            // Retail heading 0x80 has a positive X and zero Y forward component.
            camera = {level->startX, level->startY, 0.0};
            hud = {};
            screen = Screen::Level;
            message.clear();
            audio.playMusic(explorationMusic(level->number), true);
            // Prime enemy visibility while keeping the first weapon frame on screen.
            updateLevel(ActorSystem::Tick);
            level->actors.weaponAnimation.resetTime();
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

        void activate(MainAction action)
        {
            audio.playSoundOneShot("CLICK.VOC");
            switch (action)
            {
            case NewGame:
                newGame();
                break;
            case Load:
                returnFromSlots = screen;
                screen = Screen::Slots;
                break;
            case Settings:
                returnFromSetup = screen;
                screen = Screen::Setup;
                break;
            case Exit:
                running = false;
                break;
            case Easy:
            case Normal:
            case Hard:
                difficulty = action;
                break;
            }
        }

        void playEncounter(const EncounterEvents &events)
        {
            for (const int slot : events.sounds)
            {
                audio.playSoundOneShot(level->sounds[slot]);
            }
            if (events.music >= 0)
            {
                const std::string cue = events.music == 0 ? explorationMusic(level->number) :
                                        "COMBAT_" + std::to_string(events.music) + ".XFM";
                audio.playMusic(cue, true);
            }
        }

        void updateLevel(double dt, bool walking = false)
        {
            if (screen != Screen::Level) return;
            EncounterEvents events;
            const uint64_t before = level->actors.ticks;
            level->update(camera, dt, events);
            hud.walking = walking;
            if (walking)
            {
                hud.bobPhase = static_cast<int>((hud.bobPhase + level->actors.ticks - before) % 16);
            }
            const int target = level->actors.aimedActor(*level, camera, freeLook);
            if (target >= 0 && target != hud.target)
            {
                events.sounds.push_back(23);
            }
            hud.target = target;
            playEncounter(events);
            if (level->actors.playerHealth == 0)
            {
                screen = Screen::MainMenu;
                message = "You were killed. Select New Game to restart.";
                audio.playMusic("INTRO.XFM", true);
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

        void click(int x, int y)
        {
            message.clear();
            if (screen == Screen::MainMenu)
            {
                for (int i = 0; i < std::size(MainButtons); ++i)
                {
                    if (inside(x, y, MainButtons[i].bounds))
                    {
                        activate(static_cast<MainAction>(i));
                        break;
                    }
                }
            }
            else if (screen == Screen::Setup)
            {
                if (inside(x, y, {246, 3, 73, 20}))
                {
                    back();
                }
                else if (inside(x, y, {236, 180, 78, 16}))
                {
                    running = false;
                }
                else if (inside(x, y, {2, 3, 72, 20}))
                {
                    audio.playSoundOneShot("CLICK.VOC");
                    returnFromSlots = screen;
                    screen = Screen::Slots;
                }
                else if (music.click(x, y) || sound.click(x, y))
                {
                    ++volumeRevision;
                    audio.setMusicVolume(music.gain());
                    audio.setSoundVolume(sound.gain());
                    audio.playSoundOneShot("CLICK.VOC");
                }
                else
                {
                    message = "Setup controls and saved games are pending";
                }
            }
            else if (screen == Screen::Slots)
            {
                if (inside(x, y, {111, 178, 86, 22}))
                {
                    back();
                }
                else
                {
                    message = "No saved games";
                }
            }
            else if (!useDoor())
            {
                fire();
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
            else if (k == SDLK_ESCAPE)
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
            else if (screen == Screen::Level && (k == SDLK_LCTRL || k == SDLK_RCTRL))
            {
                fire();
            }
            else if (screen == Screen::Level && k == SDLK_m)
            {
                hud.showMap = !hud.showMap;
            }
            else if (screen == Screen::Level && k == SDLK_t)
            {
                hud.showTarget = !hud.showTarget;
            }
            else if ((screen == Screen::Setup || screen == Screen::Slots) && k == SDLK_RETURN)
            {
                back();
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
            case Screen::Level:
                break;
            }
            throw std::logic_error("No menu artwork for this screen");
        }

        std::string title() const
        {
            const std::string base = "The Terminator: Rampage";
            if (!message.empty())
            {
                return base + " - " + message;
            }
            if (screen != Screen::Level) return base;
            return base + " - " + level->name + " | Health " + std::to_string(level->actors.playerHealth) +
                   " | Beretta " + std::to_string(level->actors.ammunition);
        }
    };

    fs::path executableDirectory()
    {
        std::unique_ptr<char, decltype(&SDL_free)> base(SDL_GetBasePath(), SDL_free);
        return base ? fs::path(base.get()) : fs::current_path();
    }

    struct Display
    {
        Window window;
        Renderer renderer;
        ScopedUiTextureRef menuTexture;
        std::unique_ptr<LevelRenderer> scene;
        std::unique_ptr<GameplayHud> hud;
        uint64_t levelGeneration = 0;
        std::optional<Screen> uploadedMenu;
        int uploadedDifficulty = -1;
        int uploadedVolumeRevision = -1;
        Options options;
        bool modernInterface;

        Display(bool modern, bool checking)
        {
            const auto root = executableDirectory();
            options.setGraphics_ScreenWidth(960);
            options.setGraphics_ScreenHeight(600);
            options.setGraphics_GraphicsAPI(static_cast<int>(RenderBackendType::Sdl2DSoft3D));
            options.setGraphics_ModernInterface(false);
            options.setGraphics_ResolutionScale(1.0);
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
            modernInterface = modern || options.getGraphics_ModernInterface();
            const auto backend = modern ? RenderBackendType::Vulkan : static_cast<RenderBackendType>(options.getGraphics_GraphicsAPI());
            const bool vulkan = backend == RenderBackendType::Vulkan;
#ifndef HAVE_VULKAN
            if (vulkan)
            {
                throw std::runtime_error("Modern Vulkan rendering needs Vulkan development files at CMake configure "
                                         "time. Install them and rebuild.");
            }
#endif
            const int w = checking ? ScreenWidth : options.getGraphics_ScreenWidth();
            const int h = checking ? ScreenHeight : options.getGraphics_ScreenHeight();
            if (!window.init(w, h, RenderWindowMode::Window, vulkan ? SDL_WINDOW_VULKAN : 0, 0, true))
            {
                throw std::runtime_error(std::string("Could not open the game window: ") + SDL_GetError());
            }
            window.setTitle("The Terminator: Rampage");
            const auto resolution = [this, vulkan]() {
                if (vulkan || modernInterface)
                {
                    return options.getGraphics_ResolutionScale();
                }
                return ScreenHeight / static_cast<double>(std::max(1, window.getPixelDimensions().y));
            };
            fs::path data = root / "data";
            if (vulkan && !fs::exists(data / "shaders/Basic.spv"))
            {
                data = root / "../data";
            }
            const std::string assets = data.string() + "/";
            if (!renderer.init(&window, backend, resolution, 1, DitheringMode::None, false, assets))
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

        void draw(Game &game)
        {
            RenderCamera camera;
            if (game.screen == Screen::Level)
            {
                if (!scene || levelGeneration != game.levelGeneration)
                {
                    scene = std::make_unique<LevelRenderer>(renderer, *game.level);
                    hud = std::make_unique<GameplayHud>(renderer, *game.level);
                    levelGeneration = game.levelGeneration;
                }
                const Camera &c = game.camera;
                camera.init(Double3(c.x, 0.5, c.y), 90.0 - MathUtils::radToDeg(c.angle), MathUtils::radToDeg(c.pitch),
                            options.getGraphics_VerticalFOV(), window.getSceneViewAspectRatio(), 1.0);
                UiDrawCommandList ui;
                ui.addElements(hud->draw(*game.level, c, game.hud, window));
                scene->draw(*game.level, camera, c.angle, ui);
                return;
            }

            if (uploadedMenu != game.screen || uploadedDifficulty != game.difficulty || uploadedVolumeRevision != game.volumeRevision)
            {
                auto texture = menuTexture.lockTexels();
                if (!texture.isValid())
                {
                    throw std::runtime_error("Could not upload the retail menu");
                }
                auto pixels = texture.getTexels32();
                const Frame &art = game.menuArt();
                std::copy(art.begin(), art.end(), pixels.begin());
                if (game.screen == Screen::MainMenu)
                {
                    const auto &r = MainButtons[game.difficulty].bounds;
                    const uint32_t color = Color(89, 107, 161).toRGBA();
                    for (int x = r.x; x < r.x + r.w; ++x)
                    {
                        pixels.set(x, r.y, color);
                        pixels.set(x, r.y + r.h - 1, color);
                    }
                    for (int y = r.y; y < r.y + r.h; ++y)
                    {
                        pixels.set(r.x, y, color);
                        pixels.set(r.x + r.w - 1, y, color);
                    }
                }
                else if (game.screen == Screen::Setup)
                {
                    game.music.draw(pixels);
                    game.sound.draw(pixels);
                }
                menuTexture.unlockTexels();
                uploadedMenu = game.screen;
                uploadedDifficulty = game.difficulty;
                uploadedVolumeRevision = game.volumeRevision;
            }
            RenderElement2D element(menuTexture.get(), window.getLetterboxRect());
            UiDrawCommandList ui;
            ui.addElements({&element, 1});
            RenderFrameSettings settings;
            settings.clearColor = Colors::Black;
            renderer.submitFrame(RenderDrawCommandList(), ui, camera, settings);
        }

        void mouseLook(Camera &camera, Int2 delta) const
        {
            const Int2 size = window.getLogicalDimensions();
            const double scale = 100.0 / std::max(1, std::min(size.x, size.y));
            const double yaw = delta.x * scale * options.getInput_HorizontalSensitivity();
            const double pitch = delta.y * scale * options.getInput_VerticalSensitivity() *
                                 (options.getInput_InvertVerticalAxis() ? 1 : -1);
            turnCamera(camera, MathUtils::degToRad(yaw), MathUtils::degToRad(pitch),
                       MathUtils::degToRad(options.getInput_CameraPitchLimit()));
        }
    };

    void play(Game &game, bool modern)
    {
        Display display(modern, false);
        game.freeLook = display.modernInterface;
        game.music.load(display.options.getAudio_MusicVolume());
        game.sound.load(display.options.getAudio_SoundVolume());
        AdLibDevice::init();
        game.audio.init(game.music.gain(), game.sound.gain(), 16, 0, false, "", "");
        game.audio.playMusic("INTRO.XFM", true);
        int savedVolumeRevision = game.volumeRevision;
        bool focused = (SDL_GetWindowFlags(display.window.window) & SDL_WINDOW_INPUT_FOCUS) != 0;
        bool captured = false;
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
        };
        auto last = std::chrono::steady_clock::now();
        while (game.running)
        {
            SDL_Event e;
            while (SDL_PollEvent(&e))
            {
                if (e.type == SDL_QUIT)
                {
                    game.running = false;
                }
                else if (e.type == SDL_KEYDOWN && !e.key.repeat)
                {
                    game.key(e.key.keysym.sym);
                }
                else if (e.type == SDL_WINDOWEVENT)
                {
                    if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                    {
                        focused = false;
                    }
                    else if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
                    {
                        focused = true;
                    }
                    else if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED && e.window.data1 > 0 && e.window.data2 > 0)
                    {
                        display.renderer.resize(e.window.data1, e.window.data2);
                    }
                }
                else if (e.type == SDL_MOUSEMOTION && captured)
                {
                    display.mouseLook(game.camera, Int2(e.motion.xrel, e.motion.yrel));
                }
                else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT)
                {
                    if (game.screen == Screen::Level)
                    {
                        if (focused)
                        {
                            game.click(0, 0);
                        }
                    }
                    else
                    {
                        const double scale = display.window.getLogicalToPixelScale();
                        const Int2 pixel(static_cast<int>(e.button.x * scale), static_cast<int>(e.button.y * scale));
                        if (display.window.letterboxContains(pixel))
                        {
                            const Int2 point = display.window.nativeToOriginal(pixel);
                            game.click(point.x, point.y);
                        }
                    }
                }
                syncMouse();
            }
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
            if (game.screen == Screen::Level && focused)
            {
                const uint8_t *keys = SDL_GetKeyboardState(nullptr);
                game.camera.angle += (keys[SDL_SCANCODE_RIGHT] - keys[SDL_SCANCODE_LEFT]) * 2.4 * dt;
                const int forward =
                    (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP]) - (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN]);
                const int sideways = keys[SDL_SCANCODE_D] - keys[SDL_SCANCODE_A];
                const double speed =
                    dt * (keys[SDL_SCANCODE_LSHIFT] ? 4.0 : 2.3) / std::max(1.0, std::hypot(forward, sideways));
                const Double2 before(game.camera.x, game.camera.y);
                moveCamera(*game.level, game.camera, forward * speed, sideways * speed);
                const bool walking = before != Double2(game.camera.x, game.camera.y);
                game.updateLevel(std::min(elapsed, 0.25), walking);
                syncMouse();
            }

            display.window.setTitle(game.title().c_str());
            if (!(SDL_GetWindowFlags(display.window.window) & SDL_WINDOW_MINIMIZED))
            {
                display.draw(game);
            }
            SDL_Delay(8);
        }
    }

    std::vector<uint32_t> captureView(Display &display, Game &game)
    {
        display.draw(game);
        const Surface image = display.renderer.getScreenshot();
        if (!image.get())
        {
            throw std::runtime_error("Could not read the renderer's framebuffer");
        }
        const auto src = image.getPixels();
        std::vector<uint32_t> result;
        result.reserve(ScreenWidth * ScreenHeight);
        for (int y = 0; y < ScreenHeight; ++y)
        {
            for (int x = 0; x < ScreenWidth; ++x)
            {
                result.push_back(src.get((2 * x + 1) * src.getWidth() / (2 * ScreenWidth),
                                         (2 * y + 1) * src.getHeight() / (2 * ScreenHeight)));
            }
        }
        return result;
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

    std::vector<uint32_t> checkOpening(Game &game, bool vulkan)
    {
        Display display(vulkan, true);
        game.freeLook = display.modernInterface;
        game.screen = Screen::MainMenu;
        const auto menu = captureView(display, game);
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

        const SDL_Rect &button = MainButtons[NewGame].bounds;
        game.click(button.x + 1, button.y + 1);
        auto opening = captureView(display, game);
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

        if (vulkan)
        {
            display.mouseLook(game.camera, Int2(35, 0));
            const auto turned = captureView(display, game);
            display.mouseLook(game.camera, Int2(0, -25));
            if (opening == turned || turned == captureView(display, game) || game.camera.angle <= 0.0 ||
                game.camera.pitch <= 0.0)
            {
                throw std::runtime_error("Vulkan view did not respond to horizontal and vertical mouselook");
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
        return opening;
    }

    void checkRenderers(Game &game, bool modern)
    {
        if (!modern)
        {
            SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
        }
        const auto software = checkOpening(game, false);
        if (modern)
        {
            const auto gpu = checkOpening(game, true);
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
            std::cout << "Vulkan menu, opening, doors and mouselook verified (" << percent << "% reference pixels match)\n";
        }
    }

    void checkAudio()
    {
        auto &vfs = VFS::Manager::get();
        const auto cues = vfs.listFilesWithExtension("xfm");
        const auto effects = vfs.listFilesWithExtension("voc");
        if (!vfs.exists("INTRO.XFM") || !vfs.exists(explorationMusic(1).c_str()) || !vfs.exists("CLICK.VOC"))
        {
            throw std::runtime_error("Missing retail menu or opening-level audio");
        }
        AdLibDevice::init();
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
        for (const std::string &name : effects)
        {
            VOCFile effect;
            if (!effect.init(name.c_str()))
            {
                throw std::runtime_error("Could not decode " + name);
            }
        }
        std::cout << "Audio verified (" << cues.size() << " FM cues, " << effects.size() << " sound effects)\n";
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

    fs::path defaultDataPath()
    {
        const fs::path exeDir = executableDirectory();
        for (auto path : {exeDir / "gamedata/full", exeDir / "../gamedata/full", fs::current_path() / "gamedata/full",
                          fs::current_path()})
        {
            if (fs::exists(path / "GAME.MIF"))
            {
                return path;
            }
        }
        return exeDir / "gamedata/full";
    }
} // namespace

int main(int argc, char **argv)
{
    try
    {
        fs::path path;
        bool check = false, modern = false;
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view arg(argv[i]);
            if (arg == "--check")
            {
                check = true;
            }
            else if (arg == "--modern")
            {
                modern = true;
            }
            else if (arg == "--help")
            {
                std::cout << "Usage: rampage [--modern] [--check] [full-CD directory]\n"
                             "  --modern   Use Vulkan and capture the mouse for free look in the level.\n"
                             "  --check    Verify the retail menu, opening level and audio, then exit.\n";
                return 0;
            }
            else if (path.empty() && !arg.starts_with("-"))
            {
                path = argv[i];
            }
            else
            {
                throw std::runtime_error("Usage: rampage [--modern] [--check] [full-CD directory]");
            }
        }
        if (path.empty())
        {
            path = defaultDataPath();
        }
        if (!fs::is_regular_file(path / "GLOBAL.BSA") || !fs::is_regular_file(path / "GAME.MIF"))
        {
            throw std::runtime_error("Supply the full CD directory containing GLOBAL.BSA and GAME.MIF. Checked " +
                                     path.string());
        }
        VFS::Manager::get().initialize(path.string());
        auto game = std::make_unique<Game>();
        if (check)
        {
            checkAudio();
            checkRenderers(*game, modern);
            const auto &l = *game->level;
            std::cout << l.name << " | " << l.info << " | " << l.width << "x" << l.height << " | spawn " << l.startX
                      << "," << l.startY << " | " << l.placements.size() << " flats | " << l.actors.instances.size() << " enemies"
                      << " | FLOR " << std::hex << layerHash(l.floors) << " MAP1 " << layerHash(l.walls) << " MENU "
                      << menuHash(game->menu) << "\n";
        }
        else
        {
            play(*game, modern);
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
