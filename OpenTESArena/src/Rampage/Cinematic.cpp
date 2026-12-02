#include "Cinematic.h"

#include <algorithm>
#include <iostream>
#include <span>

#include "../Audio/AudioManager.h"
#include "components/vfs/manager.hpp"

namespace
{
    struct Cue { int frame, sound; };
    struct Clip { const char *name; std::span<const Cue> cues; double hold = 0.0; };
    // G.EXE 15c2 and its frame/sound lists at DS:0cc2..0d55.
    constexpr const char *Sounds[] = {"VTEC.VOC", "EXP1.VOC", "SEEKERX.VOC", "EXPLODE1.VOC", "EXPLODE3.VOC",
        "EXPLODE5.VOC", "EXPLODE6.VOC", "SPARK1.VOC", "SPARK2.VOC", "HELMET1.VOC", "HELMET2.VOC", "LIGHTS.VOC",
        "START.VOC", "DRIVE.VOC", "DRVFAST.VOC", "FIRESOFT.VOC", "FIRELOUD.VOC"};
    constexpr Cue destruction[] = {{0,7},{3,0},{5,1},{7,0},{9,2},{11,0},{14,5},{16,1},
        {21,2},{28,8},{33,4},{46,3},{54,5},{58,6},{68,5}};
    constexpr Cue elevator[] = {{1,2},{1,1}}, sequence[] = {{0,9},{6,10}}, car[] = {{12,11},{23,12},{26,13}};
    constexpr Cue test[] = {{0,14}}, tunnel[] = {{0,14},{28,4}}, cyborg[] = {{3,5}}, end[] = {{0,15}}, hand[] = {{0,16}};
    constexpr Clip ending[] = {{"metdeath.flc", destruction}, {"runelev.flc", elevator}, {"seq.flc", sequence},
        {"getcar.flc", car}, {"ctest.flc", test}, {"tunnel.flc", tunnel}, {"cybor.flc", cyborg},
        {"endflc.flc", end, 8.0}, {"handwin.flc", hand}};
    constexpr Clip assembly[] = {{"vtec.flc", {}}};
}

bool Rampage::Cinematic::isAvailable(const char *name)
{
    auto &vfs = VFS::Manager::get();
    return vfs.exists(name) || vfs.openCaseInsensitive(name);
}

bool Rampage::Cinematic::next(Frame &output, AudioManager &audio)
{
    const std::span<const Clip> clips = sequence == Ending ? std::span<const Clip>(ending) : std::span<const Clip>(assembly);
    while (++clip < static_cast<int>(clips.size()))
    {
        if (!isAvailable(clips[clip].name)) continue;
        if (movie.init(clips[clip].name) && movie.getWidth() == ScreenWidth && movie.getHeight() == ScreenHeight &&
            movie.getSecondsPerFrame() > 0)
        {
            frame = 0;
            remaining = movie.getSecondsPerFrame();
            present(output, audio);
            return true;
        }
        std::cerr << "Could not play retail movie " << clips[clip].name << '\n';
    }
    return false;
}

bool Rampage::Cinematic::update(double seconds, Frame &output, AudioManager &audio)
{
    remaining -= seconds;
    while (remaining <= 0.0)
    {
        if (++frame == movie.getFrameCount()) return false;
        remaining += movie.getSecondsPerFrame();
        if (sequence == Ending && frame == movie.getFrameCount() - 1) remaining += ending[clip].hold;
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
    if (sequence == Ending)
        for (const Cue cue : ending[clip].cues)
            if (cue.frame == frame) audio.playSoundOneShot(Sounds[cue.sound]);
}
