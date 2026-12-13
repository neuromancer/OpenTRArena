#pragma once

#include "../Audio/Midi.h"

namespace sdl2re { class Mt32Roms; }

namespace Rampage
{
    class MusicDevice final : public MidiDevice
    {
        std::shared_ptr<const sdl2re::Mt32Roms> roms;
    public:
        static constexpr int SampleRate = 48000;
        static void init(std::shared_ptr<const sdl2re::Mt32Roms> roms = {});
        MidiSongPtr open(const std::string &name) override;
    };

    std::string explorationMusic(int levelNumber);
    void setCombatMusic(MidiSong *song, int cue);
    int currentMusicCue(MidiSong *song);
}
