#pragma once

#include "Scene.h"
#include "../Assets/FLCFile.h"

class AudioManager;

namespace Rampage
{
    class Cinematic
    {
        FLCFile movie;
        int clip = -1, frame = 0;
        double remaining = 0.0, frameSeconds = 0.0;
        void present(Frame &output, AudioManager &audio);

      public:
        enum Sequence { Logos, Intro, Briefing, Assembly, Defeat, Ending, DemoLogo, DemoDefeat, DemoExit };
        const Sequence sequence;
        unsigned revision = 0;

        explicit Cinematic(Sequence sequence) : sequence(sequence) {}
        static bool isAvailable(const char *name);
        const char *clipName() const;
        bool next(Frame &output, AudioManager &audio);
        bool update(double seconds, Frame &output, AudioManager &audio);
    };
}
