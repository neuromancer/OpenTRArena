OpenTRArena
===========

Unzip the entire archive into a writable folder. Insert or mount your full PC
CD of The Terminator: Rampage, or copy GLOBAL.BSA and GAME.MIF beside the
executable or into gamedata/full/ there. Include the CD's .FLC files for movies.

For the single-level DOS demo, put its GLOBAL.BSA and DEMO.MIF in gamedata/demo/
beside the executable. Keep BSPRSNTS.IMG, BOXFRONT.IMG, COMING.IMG and PCDEATH.FLC
with them for the original title, exit screens and death movie. Rampage detects
the edition automatically. When both editions are installed, retail starts by
default. Launching from the folder containing DEMO.MIF starts the demo.

Start rampage.exe on Windows or ./rampage on Linux and macOS to open the
launcher. A data path and display options set the initial choices. You can
also edit keyboard, mouse and controller bindings.
Start game saves your choices. Use --play to start the game directly.
The game also checks the working directory and its gamedata/full/ and
gamedata/demo/ folders.
Mounted CDs and ISOs are detected automatically. Add --modern for Vulkan and
mouselook. To select a specific installation, pass its path.

    ./rampage --modern "/path/to/retail-game"
    .\rampage.exe --modern "D:\Games\Rampage"

Add --fullscreen to start in fullscreen, or press Cmd+Enter or Ctrl+Enter
to toggle it. Choose New Game to play. Press I to toggle the aiming crosshair.
In modern mode, press H to hide or show the objective arrow. Esc opens Setup,
where you can save or load in the full game.
The Linux build targets Ubuntu 24.04 x86-64 or a compatible desktop system.
Modern mode uses the system graphics driver on Windows and Linux and the
bundled MoltenVK runtime on macOS.

Controls, credits and build instructions:
https://github.com/neuromancer/OpenTRArena#readme

The matching source is available from the release tag. LICENSE.txt covers
the port's source. The licenses directory contains notices for the bundled
libraries, including the GPL-3.0 sdl2-re launcher, Slint and libADLMIDI. CMake pins the
libADLMIDI source revision in cmake/Rampage.cmake.
