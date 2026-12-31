# OpenTRArena

OpenTRArena is a native port of Bethesda Softworks’ 1993 first-person shooter **The Terminator: Rampage** for Windows, macOS, and Linux. You’ll need the original files from the full PC CD-ROM or the single-level DOS demo.

## Screenshots

<h3 align="center">The Terminator: Rampage (CD-ROM)</h3>

| [![A courtyard fountain and trees on the Cyberdyne ground floor](screenshots/cyberdyne-ground-level.png)](screenshots/cyberdyne-ground-level.png) | [![Firing the Uzi at a hovering Seeker beside the Arboretum’s stone path](screenshots/arboretum.png)](screenshots/arboretum.png) | [![A Meta-Borg in front of wall diagrams in the Security Labs, seen over a SPAS-12 shotgun](screenshots/security-labs.png)](screenshots/security-labs.png) |
| --- | --- | --- |

<h3 align="center">Launcher</h3>

<p align="center">
  <a href="screenshots/launcher-steam-controller.png"><img src="screenshots/launcher-steam-controller.png" width="500" alt="The Controller tab showing the Steam Controller’s button and pad bindings"></a>
</p>

## Download and play

[Download the latest release](https://github.com/neuromancer/OpenTRArena/releases/latest)

| Platform | Installation |
| --- | --- |
| Windows (x86-64) | Run the `-setup.exe` installer. |
| macOS | Open the DMG for Apple Silicon (`arm64`) or Intel (`x86_64`) and drag **OpenTRArena** to **Applications**. |
| Linux (x86-64) | Install the Flatpak with `flatpak install --user ./OpenTRArena-*-linux-x86_64.flatpak`, then open **OpenTRArena** from the applications menu. |
| Portable ZIP | Extract the whole ZIP. Run `rampage.exe` on Windows or `./rampage` on macOS and Linux. |

Open the launcher and choose a detected installation or mounted CD. If yours isn’t listed, choose **Add path…** and select the folder containing `GLOBAL.BSA` and either `GAME.MIF` (CD-ROM) or `DEMO.MIF` (demo). Keep the CD’s `.FLC` files for the movies. Select **Start game**.

**Modern mode** is the default in Vulkan builds, with widescreen graphics and mouselook. Clear it in the launcher or pass `--classic` for the classic 4:3 view and keyboard turning. `--play` skips the launcher and uses your saved mode. `--help` lists all options.

For the original Roland score, select **Roland MT-32** under **Music**, then **MT-32 ROMs…** and choose the folder containing your MT-32 or CM-32L control and PCM ROMs. The launcher identifies the pair. From the command line, use `--mt32-roms "/path/to/roms"`.

**Sound** controls effects independently. **Digital** plays Rampage’s original sampled effects. Choose **Off** or pass `--sound off` to hear just the music. The in-game **Setup** menu has separate music and effects volume controls.

## Controls

Rebind gameplay controls in the launcher’s **Keyboard and mouse** and **Controller** tabs.

| Default input | Action |
| --- | --- |
| WASD | Move and strafe. Hold Left Shift to run. |
| ← / → | Turn left or right |
| E or Space | Open a door |
| Ctrl or left click | Fire. Left click opens a door within reach. |
| F1–F8 | Select a weapon |
| M | Toggle the map |
| I | Toggle the crosshair (on by default in Modern mode) |
| H | Toggle the objective arrow in Modern mode |
| Esc or Tab | Open Setup to save or load a CD-ROM game |
| Cmd+Enter or Ctrl+Enter | Toggle fullscreen |
| Cmd+S or Ctrl+S | Take a screenshot |

## Build from source

Install GNU Make, CMake 3.21+, Ninja, C and C++20 compilers, and the SDL2, OpenAL, and libpng 1.6 development libraries. Modern mode requires Vulkan headers and a loader. The launcher also needs Rust 1.92+ and, on Linux, development packages for Fontconfig, D-Bus, and XKB. [Platform build dependencies](.github/workflows/cmake.yml)

```sh
git clone --recurse-submodules https://github.com/neuromancer/OpenTRArena.git
cd OpenTRArena
make modern-gui
./build/rampage
```

For a command-line build without the launcher or Rust, use `make modern` and run `./build/rampage-cli`.

## Acknowledgements

- Bethesda Softworks created [*The Terminator: Rampage*](https://en.wikipedia.org/wiki/The_Terminator:_Rampage).
- The [OpenTESArena](https://github.com/afritz1/OpenTESArena) developers built the software and Vulkan renderers, asset decoders, and engine systems used by this port.
- [libADLMIDI](https://github.com/Wohlstand/libADLMIDI) plays the retail FM score using the game’s own AdLib instrument bank.

## License

OpenTRArena’s own source uses the [MIT license](LICENSE.txt). The shared input library and Slint launcher use GPL-3.0. Release packages include their licenses and controller artwork notices. OpenAI Codex and Anthropic Claude were used during the reconstruction.
