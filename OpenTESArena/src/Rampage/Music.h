#pragma once

#include "../Audio/Midi.h"

namespace Rampage
{
    class AdLibDevice final : public MidiDevice
    {
    public:
        static void init();
        MidiSongPtr open(const std::string &name) override;
    };

    std::string explorationMusic(int levelNumber);
    void setCombatMusic(MidiSong *song, int cue);
}
