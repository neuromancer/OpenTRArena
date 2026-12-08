# OpenTRArena

OpenTRArena is a native port of Bethesda Softworks’ 1993 DOS game **The Terminator: Rampage**, built on OpenTESArena. As a Resistance fighter sent back in time, you descend through 32 floors of the Cyberdyne complex to stop Skynet.

The port plays the full retail CD release and the single-level DOS demo. Both editions use their original maps, sprites, menus, cinematics, sound effects, and AdLib score. Classic mode uses keyboard turning and software rendering. It presents the original 320×200 picture at 4:3, as it appeared on a DOS monitor. Use `--modern` for widescreen Vulkan rendering and mouselook.

## Screenshots

Three floors of the retail campaign, captured in Vulkan mode. Select an image to open it at full resolution.

| Cyberdyne Ground Level | Sublevel 9: Arboretum | Sublevel 16: Security Labs |
| --- | --- | --- |
| [![A courtyard fountain and trees on the Cyberdyne ground floor](screenshots/cyberdyne-ground-level.png)](screenshots/cyberdyne-ground-level.png) | [![Firing the Uzi at a hovering Seeker beside the Arboretum’s stone path](screenshots/arboretum.png)](screenshots/arboretum.png) | [![A Meta-Borg in front of wall diagrams in the Security Labs, seen over a SPAS-12 shotgun](screenshots/security-labs.png)](screenshots/security-labs.png) |

## Play

Choose the installer for your platform. Each platform also has a portable ZIP. [Download the latest release](https://github.com/neuromancer/OpenTRArena/releases/latest)

| Platform | Install and open |
| --- | --- |
| Windows x86-64 | Run the setup EXE, then open **OpenTRArena** from Start. |
| macOS Apple Silicon or Intel | Open the DMG for your processor, drag **OpenTRArena** to **Applications**, and open it there. |
| Linux x86-64 | Run `flatpak install --user ./OpenTRArena-*-linux-x86_64.flatpak`, then open **OpenTRArena** from your applications menu or run `flatpak run io.github.neuromancer.OpenTRArena`. |
| Portable ZIP | Extract the whole ZIP. Open `rampage.exe` on Windows or run `./rampage` on macOS and Linux. |

Mount your full PC CD or use **Add path…** to select a folder containing your CD-ROM or DOS demo files. For a portable installation, you can also put the CD files in `gamedata/full/` or the demo’s `GLOBAL.BSA` and `DEMO.MIF` in `gamedata/demo/` beside the executable.

Under **Game installation**, choose a detected **CD-ROM** or **DOS demo** by its folder. Use **Add path…** to select another game folder or a parent such as `gamedata/` containing both editions. The title banner comes from the selected installation’s main menu. On Vulkan builds, **Modern mode** starts checked. Clear it for classic rendering and keyboard turning. **Start game** remembers your selection and the installations you added.

The launcher opens with your saved selection, or the directory you passed on the command line. If that installation is unavailable, an installation in the working directory takes priority, followed by the CD-ROM and then the demo. Choose **New Game** in the demo to enter its single floor with the Beretta, Uzi, and SPAS-12. The demo displays its original notice when you select a save or load option.

With `--modern`, a labeled arrow at the top of the HUD points straight toward the nearest missing V-Tec part on your floor, even through walls. Once the floor’s parts are collected, it points to an access card if you need one, then to the stairs down. An upward arrow means the goal is ahead of you. A downward arrow means it is behind you.

Rampage searches the working directory, the executable’s directory, and mounted media. It recognizes layouts such as `gamedata/full/`, `gamedata/cdrom/`, and `gamedata/demo/`. Source builds also check `../gamedata/` relative to the executable. Rampage checks game-named folders in Steam libraries, including secondary libraries, and in common Games, GOG, and Heroic folders.

| Platform | Mounted media searched |
| --- | --- |
| Windows | Physical and virtual CD/DVD drives, including ISOs mounted in File Explorer and optical volumes mounted in folders. |
| macOS | Local volumes under `/Volumes` and CD/DVD filesystems mounted elsewhere. |
| Linux | Mounted ISO 9660 and UDF discs, including custom mount points such as `/mnt/cdrom`, and desktop mounts under `/run/media/<user>/` or `/media/`. |

| Game files | Used for |
| --- | --- |
| `GLOBAL.BSA` and `GAME.MIF` | Required for the retail campaign. They contain the maps, artwork, briefing cards, music, and sound effects. |
| `GLOBAL.BSA` and `DEMO.MIF` | Required pair from the DOS demo. Keep each edition’s archive with its own map. |
| `BSPRSNTS.IMG`, `BOXFRONT.IMG`, `COMING.IMG`, `PCDEATH.FLC` | Optional demo title, exit cards, and death movie. Put them beside `DEMO.MIF`. |
| `G.EXE` | Supplies the exact retail palette shades. Installations without it calculate similar shades from `BITENG.COL` in the archive. |
| `*.FLC` | Optional movies. Put them beside `GAME.MIF` for the opening, V-Tec assembly, and both endings. |

```sh
./rampage --modern "/path/to/retail-game"
```

This opens the launcher with that directory and **Modern mode** selected, even if you previously turned it off. Add `--play` to go straight to the game. Both renderers use the player’s light, floor fixtures, and weapon and explosion flashes.

In the full game, choose a difficulty and select **New Game** to play the briefing and enter Cyberdyne Ground Level. **Space**, **Esc**, or a left click skips the current cinematic sequence. During the victory ending, each press advances one clip.

## Controls

In the launcher, open **Keyboard and mouse** and click a binding to replace or remove it. Select **+** for an alternate binding. The **Controller** tab lets you assign buttons and axes, invert a stick, and calibrate a joystick. The diagrams also cover Steam Deck and Steam Controller. Choose **Start game** to save changes or **Cancel** to discard them.

Bindings apply during gameplay in both renderers. The menus, Escape, screenshot and fullscreen shortcuts, and retail cheat chords use their original keys. Direct launches also read the saved bindings from SDL’s per-user `OpenTRArena/controls/controls.cfg`.

| Default input | Action |
| --- | --- |
| W / S or ↑ / ↓ | Walk forward or backward |
| A / D | Strafe left or right |
| Left Shift | Hold to run |
| ← / → | Turn left or right |
| Mouse | Look around in Modern mode |
| E or Space | Open a nearby door |
| Ctrl or left click | Fire. A Ctrl tap fires on release. Hold for automatic fire. A left click opens a door within reach. |
| F1–F8 | Select an owned weapon, from the Beretta to the V-Tec PPC |
| F | Switch the M-16, AK-47, or PPC between single and automatic fire |
| + / − | Cycle M-30 ammunition or PPC power. Pressing the equipped weapon’s F7 or F8 key also cycles it. |
| M / T | Toggle the map / target identification |
| I | Toggle the aiming crosshair. It starts off. |
| H | Toggle the objective arrow during `--modern` gameplay. It starts on. |
| V | Open the V-Tec schematic. F1 opens its component list. |
| Esc or Tab | Open Setup and release the mouse. Choose **Continue** or press Esc to resume. |
| Cmd+Enter or Ctrl+Enter | Toggle fullscreen on any screen |
| Cmd+S or Ctrl+S | Save a screenshot of the current screen |

The Beretta, SPAS-12, and M-30 fire once per press. The Uzi fires two-round bursts and the HK-95 fires four-round bursts. Hold the trigger to repeat either burst.

## Saves and screenshots

In **Setup**, choose **Save**, select **<< NEW FILE >>**, type a description, and press **Enter**. Choose **Load** there or at the main menu to resume. In Setup, **S**, **L**, and **D** open the save, load, and delete screens.

Native `.rsg` saves retain floor progress, pickups, doors, enemies, destroyed scenery, and active weapon and impact animations. You can save in one renderer and resume in the other. The default location is SDL’s per-user `OpenTRArena/saves` directory. The original DOS release uses its own `.SAV` and `.SAE` files.

Press **Cmd+S** or **Ctrl+S** to save a numbered PNG such as `OpenTRArena-00000.png`. The filename appears in the game for three seconds after the capture. Screenshots go to the Desktop on macOS and to **OpenTRArena Screenshots** in the Pictures folder on Windows and Linux. If the system supplies no Pictures or Desktop location, the game uses its working directory.

## Command line

| Option | Effect |
| --- | --- |
| `--launcher` | Open game settings and the binding editor. GUI builds do this by default, including when you pass a data directory or display options. |
| `--play` | Start directly with the saved bindings and normal game-data detection |
| `--modern` | Use Vulkan at window resolution, capture the mouse for horizontal and vertical look, and show the objective arrow |
| `--fullscreen` | Start in borderless fullscreen at the desktop resolution with either renderer |
| `@N` | Start **New Game** on retail floor N, from 1 to 32. For example, `./build/rampage --modern @16` opens the Security Labs after the briefing. The demo uses floor 4. |
| `--saves-dir DIR` | Use a different directory for saved games |
| `--cheats` | Unlock the five retail cheat shortcuts in new and loaded games |
| `--check` | Verify the selected edition’s maps, menus, gameplay, and audio |
| `--help` | Show the launch options |

The original unlock also works during play. Hold **R + G + K + O** together, then release them. Once unlocked, **Ctrl+1** toggles the full-floor map, **Ctrl+2** toggles unlimited ammunition, **Ctrl+3** toggles damage protection, **Ctrl+4** grants all available weapons (eight in retail, three in the demo), and **Ctrl+5** grants clearance for the current floor. Release Ctrl between shortcuts.

## Build from source

Use CMake 3.21 or newer, C and C++20 compilers, and the SDL2, OpenAL and libpng 1.6 development libraries. The Make targets use Ninja. The optional Slint launcher needs Rust 1.92 or newer. On Linux, building the launcher also requires pkg-config and the Fontconfig, D-Bus and XKB development packages. Vulkan mode needs Vulkan headers and the loader. On macOS, the Homebrew packages are `cmake ninja sdl2 openal-soft libpng vulkan-headers vulkan-loader molten-vk`.

```sh
git submodule update --init sdl2-re
make modern-gui
./build/rampage
```

`make modern` builds the game without Rust. Run `./build/rampage-cli` to play directly. You can build either target first in the same directory. `./build/rampage` starts the game directly in a plain build and opens the launcher once you build `modern-gui`. The GUI build is also available as `./build/rampage-gui`. Both variants use the same saved controls.

With CMake directly, configure with `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release`. Add `-DSDL2_RE_LAUNCHER=ON` to enable the GUI. Build with `cmake --build build --config Release --target rampage-cli` or, with the GUI enabled, `--target rampage-gui`. Multi-configuration generators place the executables in `build/Release/`.

CMake fetches pinned versions of libADLMIDI for the game and Slint and Native File Dialog Extended for the GUI. The GUI Make target and release packages use the same cross-platform build script. [Shared launcher and build support](https://github.com/neuromancer/sdl2-re)

To check a build with the game data it detects, run either command below. The first uses SDL’s headless driver. The second also checks Vulkan rendering and mouselook.

```sh
./build/rampage --check
./build/rampage --modern --check
```

The retail check loads all 32 floors, collects all 14 components, verifies save and load during combat, and plays the available cinematics. With demo data, the check covers its menu, level, weapons, V-Tec pickup, audio, and exit sequence. To register the retail check with CTest, configure with `-DRAMPAGE_TEST_DATA_DIR="/path/to/retail-game"`.

## Acknowledgements

- Bethesda Softworks created [*The Terminator: Rampage*](https://en.wikipedia.org/wiki/The_Terminator:_Rampage).
- The [OpenTESArena](https://github.com/afritz1/OpenTESArena) developers built the software and Vulkan renderers, asset decoders, and engine systems used by this port.
- [libADLMIDI](https://github.com/Wohlstand/libADLMIDI) plays the retail FM score using the game’s own AdLib instrument bank.

## License

OpenTRArena’s own source uses the [MIT license](LICENSE.txt). The shared input library and Slint launcher use GPL-3.0. Release packages include their licenses and controller artwork notices. OpenAI Codex and Anthropic Claude were used during the reconstruction.
