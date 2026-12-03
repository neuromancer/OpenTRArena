#include "Cinematic.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iostream>
#include <span>
#include <string_view>

#include "MenuArt.h"
#include "../Audio/AudioManager.h"
#include "components/vfs/manager.hpp"

namespace
{
    struct Cue { int frame; const char *sound; };
    struct Clip { const char *name; std::initializer_list<Cue> cues{}; int hold = 0; };

    // Retail G.EXE 1400..16b4 gives the playback order and holds. DS:0c52..0dbd pairs frames with sounds.
    constexpr Clip logos[] = {{"logo1.flc", {}, 2}, {"logo2.flc", {}, 3}};
    constexpr Clip intro[] = {
        {"pan_down.flc"},
        {"away.flc", {{5, "EXPLODE5.VOC"}, {24, "STEAM2.VOC"}}},
        {"bomb.flc"},
        {"skynet.flc", {{1, "CRANE2.VOC"}, {33, "STEAM1.VOC"}, {64, "EXPLODE1.VOC"}, {87, "EXPLODE3.VOC"},
                        {112, "EXPLODE1.VOC"}, {116, "EXPLODE1.VOC"}, {121, "EXPLODE3.VOC"}, {135, "SEEKERX.VOC"}}},
        {"rentry.flc", {{1, "RENTRY.VOC"}, {36, "BORGEXP.VOC"}}},
        {"timedis.flc", {{5, "SPARK2.VOC"}}},
        {"INTXT01.IMG", {}, 6}, {"INTXT02.IMG", {}, 3},
        {"desert.flc", {{52, "THUNDER.VOC"}, {56, "THUNDER.VOC"}, {62, "THUNDER.VOC"}, {90, "TERMX.VOC"}}},
        {"hand.flc", {{1, "SPARK1.VOC"}}},
        {"INTXT06.IMG", {}, 12}, {"INTXT07.IMG", {}, 12}, {"INTXT08.IMG", {}, 12},
        {"cheyenne.flc"},
        {"morph.flc", {{45, "SPARK2.VOC"}}}
    };
    constexpr Clip briefing[] = {{"INTXT03.IMG", {}, 11}, {"INTXT04.IMG", {}, 11}, {"INTXT05.IMG", {}, 5}};
    constexpr Clip assembly[] = {{"vtec.flc"}};
    constexpr Clip defeat[] = {
        {"pcdeath.flc", {{1, "AK47.VOC"}, {3, "CSM2T800.VOC"}, {7, "AK47.VOC"}, {10, "AK47.VOC"}}},
        {"DEATHTX1.IMG", {}, 2},
        {"nuke1.flc", {{1, "EXP1.VOC"}, {33, "FLASHOLD.VOC"}}},
        {"nuke2.flc", {{1, "EXP1.VOC"}}},
        {"nukted.flc", {{1, "TED.VOC"}, {6, "FLAME1.VOC"}, {8, "FLASHOLD.VOC"}}},
        {"DEATHTX2.IMG", {}, 2},
        {"nukt800.flc", {{1, "LASER2.VOC"}, {8, "LASER1.VOC"}, {10, "LASER2.VOC"}, {15, "LASER1.VOC"}, {25, "LASER1.VOC"},
                         {42, "BEEP.VOC"}, {46, "BEEP.VOC"}, {50, "BEEP.VOC"}, {54, "BEEP.VOC"}, {58, "BEEP.VOC"},
                         {62, "BEEP2.VOC"}, {64, "BEEP2.VOC"}, {66, "BEEP2.VOC"}}, 12}
    };
    constexpr Clip ending[] = {
        {"metdeath.flc", {{0, "SPARK1.VOC"}, {3, "VTEC.VOC"}, {5, "EXP1.VOC"}, {7, "VTEC.VOC"}, {9, "SEEKERX.VOC"},
                          {11, "VTEC.VOC"}, {14, "EXPLODE5.VOC"}, {16, "EXP1.VOC"}, {21, "SEEKERX.VOC"}, {28, "SPARK2.VOC"},
                          {33, "EXPLODE3.VOC"}, {46, "EXPLODE1.VOC"}, {54, "EXPLODE5.VOC"},
                          {58, "EXPLODE6.VOC"}, {68, "EXPLODE5.VOC"}}},
        {"runelev.flc", {{1, "SEEKERX.VOC"}}}, // Retail 13b2 consumes only the first cue at frame 1.
        {"seq.flc", {{0, "HELMET1.VOC"}, {6, "HELMET2.VOC"}}},
        {"getcar.flc", {{12, "LIGHTS.VOC"}, {23, "START.VOC"}, {26, "DRIVE.VOC"}}},
        {"ctest.flc", {{0, "DRVFAST.VOC"}}},
        {"tunnel.flc", {{0, "DRVFAST.VOC"}, {28, "EXPLODE3.VOC"}}},
        {"cybor.flc", {{3, "EXPLODE5.VOC"}}},
        {"endflc.flc", {{0, "FIRESOFT.VOC"}}, 8},
        {"handwin.flc", {{0, "FIRELOUD.VOC"}}}
    };

    constexpr Clip demoLogo[] = {{"BSPRSNTS.IMG", {}, 5}};
    constexpr Clip demoDefeat[] = {{"pcdeath.flc"}};
    constexpr Clip demoExit[] = {{"BOXFRONT.IMG", {}, 5}, {"COMING.IMG", {}, 5}};
    constexpr std::span<const Clip> playlists[] = {logos, intro, briefing, assembly, defeat, ending,
                                                   demoLogo, demoDefeat, demoExit};
    constexpr double BiosTick = Rampage::ActorSystem::Tick / 2.0;
}

bool Rampage::Cinematic::isAvailable(const char *name)
{
    auto &vfs = VFS::Manager::get();
    return vfs.exists(name) || vfs.openCaseInsensitive(name);
}

const char *Rampage::Cinematic::clipName() const
{
    return playlists[sequence][clip].name;
}

bool Rampage::Cinematic::next(Frame &output, AudioManager &audio)
{
    const auto clips = playlists[sequence];
    while (++clip < static_cast<int>(clips.size()))
    {
        const auto &entry = clips[clip];
        if (!isAvailable(entry.name)) continue;
        if (std::string_view(entry.name).ends_with(".IMG"))
        {
            if (tryLoadScreen(entry.name, output))
            {
                if (sequence == DemoExit && clip == 1) audio.playMusic("LOGO.XFM", false);
                frame = -1;
                remaining = entry.hold * 18 * BiosTick;
                ++revision;
                return true;
            }
        }
        else if (movie.init(entry.name) && movie.getWidth() == ScreenWidth && movie.getHeight() == ScreenHeight)
        {
            // G.EXE 665a divides the FLC's millisecond delay by 55 and waits at least one BIOS tick.
            frameSeconds = std::max(1LL, std::llround(movie.getSecondsPerFrame() * 1000.0) / 55) * BiosTick;
            frame = 0;
            remaining = 0.0;
            present(output, audio);
            return true;
        }
        std::cerr << "Could not play retail cinematic asset " << entry.name << '\n';
    }
    return false;
}

bool Rampage::Cinematic::update(double seconds, Frame &output, AudioManager &audio)
{
    remaining -= seconds;
    while (remaining <= 0.0)
    {
        if (frame < 0 || ++frame == movie.getFrameCount()) return false;
        present(output, audio);
    }
    return true;
}

void Rampage::Cinematic::present(Frame &output, AudioManager &audio)
{
    const auto &palette = movie.getFramePalette(frame);
    std::transform(movie.getPixels(frame), movie.getPixels(frame) + output.size(), output.begin(),
                   [&](uint8_t index) { return palette[index].toRGBA(); });
    ++revision;
    const auto &entry = playlists[sequence][clip];
    remaining += frameSeconds;
    if (frame == movie.getFrameCount() - 1) remaining += entry.hold * 18 * BiosTick;
    for (const Cue cue : entry.cues)
        if (cue.frame == frame) audio.playSoundOneShot(cue.sound);
}
