OpenTRArena
===========

On Windows, run the setup EXE and open OpenTRArena from Start. On macOS,
drag OpenTRArena from the DMG to Applications. On Linux, install the Flatpak
with "flatpak install --user ./OpenTRArena-*-linux-x86_64.flatpak" and open
OpenTRArena from the applications menu.

For a portable installation, unzip the entire archive into a writable folder.
Start rampage.exe on Windows or ./rampage on Linux and macOS.

Mount your full PC CD of The Terminator: Rampage or select its folder in the
launcher. The CD uses GLOBAL.BSA and GAME.MIF. Include the .FLC files for
movies. The single-level DOS demo uses its own GLOBAL.BSA and DEMO.MIF.
Keep BSPRSNTS.IMG, BOXFRONT.IMG, COMING.IMG and PCDEATH.FLC with them for
the original title, exit screens and death movie.

Under Game installation, choose a detected CD-ROM or DOS demo. Each
entry shows its folder. Use Add path to select another installation or a
gamedata folder containing both editions. The banner uses the selected game's
original menu lettering.
The "Modern mode" checkbox starts enabled. Clear it for classic rendering
and keyboard turning. You can also edit keyboard, mouse and controller bindings.
Start game remembers your selection and added installations. Use --play to
start the game directly. Automatic discovery checks the working directory,
the executable's gamedata folders and common game libraries. A game in the
working directory takes priority, followed by the CD-ROM and then the demo.
Mounted CDs and ISOs are detected automatically. Direct play uses your saved
mode and defaults to Modern. Pass --classic or --modern to choose a mode.
To select a specific installation, pass its path.

    ./rampage --play "/path/to/retail-game"
    .\rampage.exe --play --classic "D:\Games\Rampage"

Add --fullscreen to start in fullscreen, or press Cmd+Enter or Ctrl+Enter
to toggle it. Choose New Game to play. The aiming crosshair starts on in Modern
mode. Press I to toggle it in either mode. In Modern mode, H toggles the
objective arrow. Esc opens Setup, where you can save or load in the full game.
The Linux build targets Ubuntu 24.04 x86-64 or a compatible desktop system.
Modern mode uses the system graphics driver on Windows and Linux and the
bundled MoltenVK runtime on macOS.

For Roland music, select Roland MT-32 under Music and use MT-32 ROMs… to
choose your folder of MT-32 or CM-32L control and PCM ROMs. The standalone
player also accepts --mt32-roms DIR.
Sound controls effects separately. Choose Digital for the original sampled
effects or Off to hear just the music. The player also accepts --sound off.

Controls, credits and build instructions:
https://github.com/neuromancer/OpenTRArena#readme

The matching source is available from the release tag. LICENSE.txt covers
the port's source. The licenses directory contains notices for the bundled
libraries, including the GPL-3.0 sdl2-re launcher, Slint, libADLMIDI and
Munt's libmt32emu.
