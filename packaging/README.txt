OpenTRArena
===========

Unzip the entire archive into a writable folder. Insert or mount your full PC
CD of The Terminator: Rampage, or copy GLOBAL.BSA and GAME.MIF beside the
executable or into gamedata/full/ there. Include the CD's .FLC files for movies.

For the single-level DOS demo, put its GLOBAL.BSA and DEMO.MIF in gamedata/demo/
beside the executable. Keep BSPRSNTS.IMG, BOXFRONT.IMG, COMING.IMG and PCDEATH.FLC
with them for the original title, exit screens and death movie.

Start rampage.exe on Windows or ./rampage on Linux and macOS to open the
launcher. Under Game installation, choose a detected CD-ROM or DOS demo. Each
entry shows its folder. Use Add path to select another installation or a
gamedata folder containing both editions. The banner uses the selected game's
original menu lettering.
The "Modern mode" checkbox starts enabled. Clear it for classic rendering
and keyboard turning. You can also edit keyboard, mouse and controller bindings.
Start game remembers your selection and added installations. Use --play to
start the game directly. Automatic discovery checks the working directory,
the executable's gamedata folders and common game libraries. A game in the
working directory takes priority, followed by the CD-ROM and then the demo.
Mounted CDs and ISOs are detected automatically. Add --modern for Vulkan and
mouselook. To select a specific installation, pass its path.

    ./rampage --modern "/path/to/retail-game"
    .\rampage.exe --modern "D:\Games\Rampage"

Add --fullscreen to start in fullscreen, or press Cmd+Enter or Ctrl+Enter
to toggle it. Choose New Game to play. Press I to toggle the aiming crosshair.
In Modern mode, press H to hide or show the objective arrow. Esc opens Setup,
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
