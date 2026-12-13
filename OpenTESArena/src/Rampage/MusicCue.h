#pragma once

#include "Music.h"
#include <cstdint>
#include <span>

namespace Rampage
{
    // Both synthesizers follow the same walk/combat transitions at XMIDI bar and loop markers.
    class MusicCue : public MidiSong
    {
    public:
        static constexpr int SampleRate = MusicDevice::SampleRate;
        using Trigger = void (*)(void *, unsigned, size_t);
        using LoopEnd = void (*)(void *);
        void getFormat(int *rate) final { *rate = SampleRate; }
        virtual double position() = 0;
        virtual void rewind() = 0;
        virtual void setMarkers(Trigger trigger, LoopEnd loopEnd, void *user) = 0;
    };

    std::unique_ptr<MusicCue> openMt32Cue(std::shared_ptr<const sdl2re::Mt32Roms> roms,
                                          std::span<const uint8_t> sequence, const std::string &filename);
}
