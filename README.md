# OpenTRArena

OpenTRArena is a native port of Bethesda’s *The Terminator: Rampage*. It uses OpenTESArena’s Vulkan and software renderers with the full retail game's maps, textures, sprites, and menus. **New Game** opens **Cyberdyne Ground Level**. [Upstream OpenTESArena](https://github.com/afritz1/OpenTESArena)

The ground level has 49 Skimmers and 51 Seekers at their retail map locations. Skimmers turn to fire and change position. Seekers pursue you and explode on contact. Both can be destroyed with the starting Beretta. Additional enemy types, weapons, and the final objective are still in development.

The gameplay HUD shows the floor name, score, and ammunition at the upper left. The green **H** and blue **A** bars show health and armor. The lower-right map displays your position and heading. Aim at an enemy to see its identification, portrait, and remaining health.

The first door straight ahead of the spawn swings inward. The ground level also has sliding doors. After you open a door, it stays open within two map cells and closes automatically when you move away.

Walk over ammunition, medical supplies, and armor repairs to collect them. Face a stairwell or elevator and walk forward into it to change floors. The two ground-level exits are at map coordinates **(98, 60)** and **(39, 98)**. Sublevels 4 through 23 each require their own access card to descend. The HUD shows **ACCESS** once you have clearance. You keep your health, armor, ammunition, and score when you backtrack.

## Build and play

Use CMake 3.21 or newer, C and C++20 compilers, and development files for SDL2 and OpenAL. For modern mode, install Vulkan headers and the loader before configuring. On macOS, Homebrew provides the dependencies with `brew install sdl2 openal-soft vulkan-loader molten-vk`. [MoltenVK](https://github.com/KhronosGroup/MoltenVK)

CMake downloads a pinned release of libADLMIDI on the first build. It plays the FM score with the retail AdLib instrument bank. [libADLMIDI source and license](https://github.com/Wohlstand/libADLMIDI/tree/v1.6.2.1#license)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
./build/rampage --modern /path/to/retail-game
```

Pass a directory containing **GLOBAL.BSA** and **GAME.MIF** from the full game. If those files are in `gamedata/full` in the repository or beside the executable, the directory argument is optional. Multi-configuration builds put the executable in the configuration directory, for example `build/Release/rampage.exe`.

`--modern` enables Vulkan at window resolution and horizontal and vertical mouselook. The renderer prints the selected GPU at startup. Launch without the flag for the classic software view and keyboard turning.

Both modes play the retail intro music at the main menu and the exploration theme for each floor. Enemies that spot you trigger combat music. Menu buttons, pickups, doors, gunfire, and enemies use the retail sound effects. In **Setup**, click **Music On** or **Sound On** to mute or unmute each one, or click a volume step to set its level. The game saves these settings between sessions.

| Action | Input |
| --- | --- |
| Start the first level | Click **New Game**, press **N**, or press **Enter** |
| Walk / strafe | W and S or Up and Down / A and D |
| Look / run | Mouse in modern mode, Left and Right to turn / hold left Shift |
| Open a nearby door | E, Space, or left click |
| Fire the Beretta | Ctrl, or left click when not opening a door |
| Toggle the map / target identification | M / T |
| Release the mouse and open setup | Esc or Tab |
| Save / load / delete a game | S / L / D in Setup, or L at the main menu to load |
| Return to the level | Continue, Enter, or Esc |

## Save and resume

During play, press **Esc**, choose **Save**, and select **<< NEW FILE >>**. Enter a description of up to 24 characters and press **Enter** or click **Save**. Choose an existing row to overwrite it. **Load** is available from the main menu and from Setup. Each row shows the description, floor, and score. Click a row or select it with the arrow keys and press **Enter**. **Esc** cancels. Overwrite and delete both ask for confirmation.

Saves retain your position and view, health, armor, ammunition, access cards, score, and enemies defeated on earlier floors. The current floor also retains its pickups, door positions, and enemies in mid-fight. You can switch between classic and modern mode between sessions.

The port writes native `.rsg` files in SDL’s per-user `OpenTRArena/saves` directory. To choose another location, launch with `--saves-dir /path/to/saves`. The original DOS `.SAV` and `.SAE` pairs use a separate format and currently require the DOS game.

## Verify the build

```sh
./build/rampage --check /path/to/retail-game
./build/rampage --modern --check /path/to/retail-game
```

The first command checks the menu, HUD, enemies, doors, round trips between floors, and the first access-card gate. It creates temporary saves to verify resuming a fight, overwriting, deleting, and recovering from a damaged file. It uses SDL’s headless driver and also renders samples from each of the 14 retail FM cues and decodes all 77 sound effects without opening an audio device. The second command repeats the gameplay checks on Vulkan, compares the opening view with the software renderer, and checks both mouselook axes. Configure with `-DRAMPAGE_TEST_DATA_DIR=/path/to/retail-game` to register the headless check with CTest.

The fork's build rules live in `cmake/Rampage.cmake`, and its game-specific code lives in `OpenTESArena/src/Rampage`. The top-level build selects Rampage by default.
