# Terminator Rampage retail port

The target is the complete CD release. Use Capstone disassembly of retail `G.EXE` to establish original behavior, translate it into native C++, and check it against the files on the same disc. Use the demo for leads on symbols, comments, or asset variants when a retail routine needs further explanation.

## First milestone

The native executable opens the retail `MAINMENU.MNU`. New Game loads **Cyberdyne Ground Level** from `GAME.MIF`. The two 100 × 100 layers contain 10,000 words each. The header places the player at (16.5, 28.5) and the starting view faces increasing map X. The level references `LEVEL1.INF` and contains 622 sprite placements. The viewer draws the disc’s surface textures and first sprite frames. Its movement, collision, and immediate door opening are initial implementations. [Level loader](../OpenTESArena/src/Rampage/Level.cpp) · [Native scene](../OpenTESArena/src/Rampage/Scene.cpp)

The menu uses the CD image’s embedded palette and its seven retail button rectangles and hotkeys. New Game, the setup and load screens, difficulty selection, and exit respond to input. Difficulty-dependent combat, setup settings, and save files belong to later milestones. [Native menu](../OpenTESArena/src/Rampage/Main.cpp)

Run `ctest --test-dir build --output-on-failure` with the supplied CD archive present. The retail test follows New Game from the menu, decodes the referenced textures and sprites, renders a frame, and checks the menu’s RGBA fingerprint, both layer fingerprints, the spawn, the INF, and the number of placements. [Build and controls](../README.md)

## Reproducing the disassembly

The supplied CD’s packed `G.EXE` SHA-256 is `97c62e8b7e90ef7b5aa8b9110e5f151aef0e784c72dc8a5331d056125c28d4c4`. After building the project, unpack that copy with Deark’s PKLITE module. The addresses below are hexadecimal byte offsets in the unpacked MZ **load module**, starting after the MZ header. The disassembly tool prints the module hash for comparison. [Capstone Python API](https://www.capstone-engine.org/lang_python.html) · [Disassembly tool](../tools/disassemble.py)

```sh
mkdir -p build/research
deark -m pklite -od build/research -o retail build/gamedata/full/G.EXE
python3 tools/disassemble.py build/research/retail.000.exe 0xe94c --size 48
python3 tools/disassemble.py build/research/retail.000.exe 0x13af8 --cs 0x13af --size 96
```

With Deark 1.7.2 the module SHA-256 is `51341aa02f4d7d412995cecd346c4a28fa858bbe072beb032b96314af563c28b`.

| Retail module offset | What the original does | Port implication |
| --- | --- | --- |
| `0xe94c`, `0xe953`, `0xec04` | Reads the MHDR payload at DS:833a, takes the byte at +18 for a new game, then skips that many length-prefixed LEVL records. | Read the selected record directly. The retail starting index is zero. |
| `0xea5a`, `0xea7d`, `0xeaec`, `0xeb60` | Dispatches FLOR, MAP1, and INFO. The two layers use the same decompression call. The layer begins with its decoded byte count. | Decode both word grids, validate their dimensions, then resolve INFO in the archive. |
| `0xebcf`, `0xebe7`, `0xe987`, `0x1acf` | Copies the grid a row at a time into a 128-word stride. Copies the first MHDR X/Y pair to the player. A seven-bit shift converts the positions to cells. | Store the logical grid at its declared width and divide the spawn coordinates by 128. |
| `0x04c3`, `0xf903` | Initializes heading to 0x80. The movement routine uses two signed lookup tables, whose entries at that heading are (32767, 0). | Start facing positive X in map coordinates. |
| `0x4c14`, `0x13af8`, `0x15050` | Passes the descriptor at 160f:3c61 to the menu routine. Its table has seven 100-byte static records containing bounds, hotkeys, state, and callbacks. | Use the CD artwork with the original activation areas. Normal is initially selected. |

The retail BSA also contains `RAMPAGE.TFA`, a Turbo Profiler areas file naming the original build path. The demo ZIP and its BSA yielded zero named MAP, SYM, TDS, or DBG sidecars. Keep the profiler file and the matching demo resources as research leads.

## Remaining milestones

1. **Match the opening room.** Trace the retail projection, palette shading, sprite anchors, diagonal collision, and door animation from the map-cell and rendering routines. Use fixed camera positions on level 1 to test occlusion and door traversal. Add the retail HUD and weapon overlay. Pass when the player can walk from spawn through a correctly animated door with the expected HUD.
2. **Implement one complete encounter.** Follow retail input, timers, actor state, pickups, and sound calls. Turn the identified tables into tests for one enemy, one weapon, ammo consumption, damage, death, and an item pickup. Extend to the other weapon and actor types using the same evidence.
3. **Support floor changes and persistence.** Trace stair and elevator dispatch, access-card checks, level entry coordinates, inventory retention, and the save-slot format. Test a round trip between two floors and a save/load cycle after opening a door and taking a pickup.
4. **Finish the campaign.** Validate each of the 32 named floors, V-Tec part collection, the Meta-Node encounter, and the ending. Use `MANUALS/RAMPAGE.TXT` and `HINTS/HINTS.TXT` on the CD to choose progression checks. Record original routine offsets and observed state changes for each remaining difference.
