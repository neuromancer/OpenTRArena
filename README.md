# OpenTRArena

OpenTRArena is a native port of Bethesda’s *The Terminator: Rampage*. It uses OpenTESArena’s Vulkan and software renderers with the full retail game's maps, textures, sprites, menus, and cinematics. **New Game** plays the mission briefing and opens **Cyberdyne Ground Level**. [Upstream OpenTESArena](https://github.com/afritz1/OpenTESArena)

The ground level has 49 Skimmers and 51 Seekers at their retail map locations. Skimmers turn to fire and change position. Seekers pursue you and explode on contact. You start with a Beretta and can find an Uzi 9mm on floor 2. Both weapons use the same bullets.

The CSM-101 Infiltrator first appears on floor 3, the T-800 on floor 8, the Meta-Borg on floor 16, the Meta-Guard on floor 24, and the Meta-Node on floor 32. The Infiltrator sheds its disguise when badly damaged. Downed humanoids can regenerate and stand up again. A destroyed enemy can leave ammunition on the floor.

Easy doubles ammunition pickups, healing, repairs, enemy drop chances, and kill scores. Normal uses the retail base values. Hard halves them, rounding down. The DOS executable applies overlapping tests that cancel both adjustments. This port applies the selected adjustment once.

The gameplay HUD shows the floor name, score, and ammunition at the upper left. The green **H** and blue **A** bars show health and armor. The lower-right map displays your position and heading. Aim at an enemy to see its identification, portrait, and remaining health.

The first door straight ahead of the spawn swings inward. The ground level also has sliding doors. After you open a door, it stays open within two map cells and closes automatically when you move away.

Walk over ammunition, medical supplies, and armor repairs to collect them. Face a stairwell or elevator and walk forward into it to change floors. The two ground-level exits are at map coordinates **(98, 60)** and **(39, 98)**. Sublevels 4 through 23 each require their own access card to descend. The HUD shows **ACCESS** once you have clearance.

On floor 2 you can pick up the Uzi at **(90, 70)** and V-Tec component 12, **Power Couplings**, at **(82, 69)**. The Uzi equips automatically. NeuroScan announces floors containing components, and each new part appears on the schematic. Collect all 14 to see the assembly movie and equip the PPC. It fires at 50, 100, 150, or 200 watts. Each shot draws that much from the core’s 1,000-unit heat reserve, which recovers 11 units per simulation tick. The two highest settings pierce the Meta-Node’s armor. Destroy it with the assembled PPC to see the retail ending. [Retail V-Tec briefing](https://smetisteher.cz/manualy/trampage_manual.pdf#page=29)

## Build and play

Use CMake 3.21 or newer, C and C++20 compilers, and development files for SDL2 and OpenAL. For modern mode, install Vulkan headers and the loader before configuring. On macOS, Homebrew provides the dependencies with `brew install sdl2 openal-soft vulkan-loader molten-vk`. [MoltenVK](https://github.com/KhronosGroup/MoltenVK)

CMake downloads a pinned release of libADLMIDI on the first build. It plays the FM score with the retail AdLib instrument bank. [libADLMIDI source and license](https://github.com/Wohlstand/libADLMIDI/tree/v1.6.2.1#license)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
./build/rampage --modern /path/to/retail-game
```

Pass a directory containing **GLOBAL.BSA** and **GAME.MIF** from the full game. If those files are in `gamedata/full` in the repository or beside the executable, the directory argument is optional. Multi-configuration builds put the executable in the configuration directory, for example `build/Release/rampage.exe`.

Keep the retail **.FLC** files beside **GAME.MIF** to play the movies. The two logos and opening story play at launch. **New Game** shows three briefing cards, and loading a save resumes directly. Dying plays the defeat sequence and returns to the main menu. Press **Space**, **Esc**, or the left mouse button to skip the current sequence.

Collecting all 14 components plays **VTEC.FLC**. Victory plays **METDEATH**, **RUNELEV**, **SEQ**, **GETCAR**, **CTEST**, **TUNNEL**, **CYBOR**, **ENDFLC**, and **HANDWIN**, then opens the score screen. During victory, each skip advances one clip. Missing movies are skipped. The story, briefing, and defeat cards are in **GLOBAL.BSA**, and the completed schematic appears if **VTEC.FLC** is missing.

`--modern` enables Vulkan at window resolution and horizontal and vertical mouselook. The renderer prints the selected GPU at startup. Launch without the flag for the classic software view and keyboard turning.

Both modes play the retail intro music at the main menu and the exploration theme for each floor. Enemies that spot you trigger combat music. Menu buttons, pickups, doors, gunfire, and enemies use the retail sound effects. In **Setup**, click **Music On** or **Sound On** to mute or unmute each one, or click a volume step to set its level. The game saves these settings between sessions.

| Action | Input |
| --- | --- |
| Start the first level | Click **New Game**, press **N**, or press **Enter** |
| Walk / strafe | W and S or Up and Down / A and D |
| Look / run | Mouse in modern mode, Left and Right to turn / hold left Shift |
| Open a nearby door | E, Space, or left click |
| Select a weapon | F1–F8 in inventory order, from Beretta to V-Tec PPC |
| Fire | Tap Ctrl to fire on release, or left click when not opening a door. Hold for automatic fire |
| Toggle automatic fire on the M-16, AK-47 or PPC | F |
| Change M-30 grenade or PPC wattage | + / −, or press the equipped weapon’s F7 / F8 key to cycle |
| View V-Tec schematic / component list | V during play / F1 in the schematic |
| Toggle the map / target identification | M / T |
| Release the mouse and open setup | Esc or Tab |
| Save / load / delete a game | S / L / D in Setup, or L at the main menu to load |
| Take a screenshot | Cmd+S or Ctrl+S on any screen |
| Return to the level | Continue, Enter, or Esc |

The Beretta, SPAS-12, and M-30 fire once per press. The Uzi fires two rounds per tap and the HK-95 fires four. Hold Ctrl or the left mouse button to repeat those bursts. The M-16, AK-47, and V-Tec PPC start in automatic mode.

Screenshots capture the current menu or the game and HUD at the window’s pixel resolution. Files are numbered from `OpenTRArena-00000.bmp`. On macOS they go to the Desktop. Windows and Linux use **OpenTRArena Screenshots** inside your Pictures folder. Linux reads the Pictures location from XDG. If the system supplies no location, the game uses its working directory. The window title shows the saved path.

## Retail cheats

Launch with `./build/rampage --cheats` (or `./build/rampage --modern --cheats` for Vulkan) to unlock the shortcuts in new and loaded games. You can also unlock them during play by holding **R + G + K + O** together and releasing them. The unlock is silent.

Use **Ctrl** with a number on the top row and release Ctrl between commands. Either key can go down first. Holding the number first lets you enter a command at your own pace, since holding Ctrl alone fires the current weapon.

| Shortcut | Retail effect |
| --- | --- |
| Ctrl+1 | Toggle the full-floor map in the upper-right corner, including item and enemy positions. |
| Ctrl+2 | Toggle unlimited ammunition. Each shot still needs a round in the selected supply or enough PPC charge. |
| Ctrl+3 | Toggle protection from health and armor damage. |
| Ctrl+4 | Grant all eight weapons, including the PPC. Ammunition, components, and score keep their current values. |
| Ctrl+5 | Grant clearance to descend from the current floor. |

The full retail executable’s cheat handler at module offset `0x0BA9` recognizes these five shortcuts. Native saves retain the unlock and toggles. Starting a new game with damage protection already active also grants all eight weapons.

The retail executable also accepts a floor number at launch. For example, run `./build/rampage --modern @4` and choose **New Game** to start on floor 4. The selector covers floors 1 through 32 and wraps after 32.

## Save and resume

During play, press **Esc**, choose **Save**, and select **<< NEW FILE >>**. Enter a description of up to 24 characters and press **Enter** or click **Save**. Choose an existing row to overwrite it. **Load** is available from the main menu and from Setup. Each row shows the description, floor, and score. Click a row or select it with the arrow keys and press **Enter**. **Esc** cancels. Overwrite and delete both ask for confirmation.

Saves retain your position and view, health, armor, ammunition, weapons, V-Tec components, access cards, score, accuracy, and enemies defeated on earlier floors. The current floor also retains its pickups, dropped ammunition, door positions, and enemies in mid-fight. A weapon change, burst, reload, or enemy recovery resumes where you saved it. You can switch between classic and modern mode between sessions.

The port writes unversioned `.rsg` files in SDL’s per-user `OpenTRArena/saves` directory. To choose another location, launch with `--saves-dir /path/to/saves`. The original DOS `.SAV` and `.SAE` pairs use a separate format and currently require the DOS game.

## Verify the build

```sh
./build/rampage --check /path/to/retail-game
./build/rampage --modern --check /path/to/retail-game
```

The first command checks the menu, HUD, enemies, doors, stairs, access cards, weapons, cheats, and saves. It loads all 32 campaign floors, collects all 14 parts at retail map locations, exercises each enemy introduced after the opening, and resumes a saved Meta-Node kill through the ending. It plays the available cinematics and reports scene counts for the intro, briefing, victory, and defeat. The check uses SDL’s headless driver, renders samples from all 14 retail FM cues, and decodes all 77 sound effects. The second command repeats the gameplay checks on Vulkan, compares the opening view with the software renderer, and checks both mouselook axes. Configure with `-DRAMPAGE_TEST_DATA_DIR=/path/to/retail-game` to register the headless check with CTest.

The fork's build rules live in `cmake/Rampage.cmake`, and its game-specific code lives in `OpenTESArena/src/Rampage`. The top-level build selects Rampage by default.
