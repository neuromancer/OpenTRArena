#include "MusicCue.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <sdl2-re/mt32.h>
#include "components/debug/Debug.h"

// Use the XMIDI sequencer from the pinned libADLMIDI sources to drive Munt.
// libADLMIDI compiles its own instance as AdlMidiSequencer.
#include "midi_sequencer_impl.hpp"

namespace
{
    class Mt32Cue final : public Rampage::MusicCue
    {
        std::shared_ptr<const sdl2re::Mt32Roms> roms;
        sdl2re::Mt32Context synth;
        BW_MidiRtInterface midi{};
        BW_MidiSequencer sequencer;
        bool seeking = false;

        static void message(void *user, unsigned status, uint8_t a, uint8_t b = 0)
        {
            auto &cue = *static_cast<Mt32Cue *>(user);
            const unsigned data = status | (unsigned(a) << 8) | (unsigned(b) << 16);
            if (cue.seeking) mt32emu_play_msg_now(cue.synth.get(), data);
            else mt32emu_play_msg(cue.synth.get(), data);
        }

        void resetSynth()
        {
            auto ctx = synth.get();
            mt32emu_flush_midi_queue(ctx);
            constexpr uint8_t reset[] = {0x7f, 0, 0, 0};
            mt32emu_write_sysex(ctx, 0x10, reset, sizeof(reset));
            // MT32MPU.ADV tables at 0128..013c: reverb, partial reserves and part channels,
            // in the contiguous Roland system area starting at 10 00 01.
            constexpr uint8_t setup[] = {0x10, 0, 1, 0, 3, 2, 3, 4, 3, 4, 3, 4, 3, 4, 4, 1, 2, 3, 4, 5, 6, 7, 8, 9};
            mt32emu_write_sysex(ctx, 0x10, setup, sizeof(setup));
            for (unsigned channel = 1; channel <= 9; ++channel)
            {
                mt32emu_play_msg_now(ctx, (0xb0 | channel) | (7 << 8) | (127 << 16));
                mt32emu_play_msg_now(ctx, (0xb0 | channel) | (10 << 8) | (64 << 16));
            }
        }

    public:
        explicit Mt32Cue(std::shared_ptr<const sdl2re::Mt32Roms> images)
            : roms(std::move(images)), synth(roms->open(SampleRate))
        {
            midi.rtUserData = this;
            midi.rt_noteOn = [](void *u, uint8_t c, uint8_t n, uint8_t v) { message(u, 0x90 | c, n, v); };
            midi.rt_noteOff = [](void *u, uint8_t c, uint8_t n) { message(u, 0x80 | c, n); };
            midi.rt_noteAfterTouch = [](void *u, uint8_t c, uint8_t n, uint8_t v) { message(u, 0xa0 | c, n, v); };
            midi.rt_controllerChange = [](void *u, uint8_t c, uint8_t n, uint8_t v) { message(u, 0xb0 | c, n, v); };
            midi.rt_patchChange = [](void *u, uint8_t c, uint8_t p) { message(u, 0xc0 | c, p); };
            midi.rt_channelAfterTouch = [](void *u, uint8_t c, uint8_t v) { message(u, 0xd0 | c, v); };
            midi.rt_pitchBend = [](void *u, uint8_t c, uint8_t msb, uint8_t lsb) { message(u, 0xe0 | c, lsb, msb); };
            midi.rt_systemExclusive = [](void *u, const uint8_t *bytes, size_t size) {
                auto &cue = *static_cast<Mt32Cue *>(u);
                if (cue.seeking) mt32emu_play_sysex_now(cue.synth.get(), bytes, static_cast<unsigned>(size));
                else mt32emu_play_sysex(cue.synth.get(), bytes, static_cast<unsigned>(size));
            };
            sequencer.setInterface(&midi);
        }

        bool load(std::span<const uint8_t> sequence, const std::string &filename)
        {
            if (!synth) return false;
            // All CD and demo TIMB lists request banks 0 (ROM) and 127 (rhythm).
            // MT32MPU.ADV:0f56 skips both when requesting custom timbres from SAMPLE.MT.
            resetSynth();
            if (sequencer.loadMIDI(sequence.data(), sequence.size())) return true;
            DebugLogWarning(filename + ": " + sequencer.getErrorString());
            return false;
        }

        size_t read(char *buffer, size_t frames) override
        {
            // Advance by the frames actually rendered, including reads that stop between events.
            // The walk/combat bar clock must also advance during rests.
            constexpr double frameTime = 1.0 / SampleRate;
            double delay = sequencer.Tick(0.0, frameTime);
            size_t rendered = 0;
            while (rendered < frames && (!sequencer.positionAtEnd() || delay > 0.0))
            {
                const auto available = std::min<size_t>(frames - rendered, std::numeric_limits<uint32_t>::max());
                const auto count = static_cast<uint32_t>(std::clamp(std::llround(delay * SampleRate), 1LL, static_cast<long long>(available)));
                mt32emu_render_bit16s(synth.get(), reinterpret_cast<int16_t *>(buffer) + 2 * rendered, count);
                rendered += count;
                delay = sequencer.Tick(count * frameTime, frameTime);
            }
            return rendered;
        }
        double position() override { return sequencer.tell(); }
        bool setLoop(bool loop) override { sequencer.setLoopEnabled(loop); return true; }
        void rewind() override { resetSynth(); sequencer.rewind(); }
        bool seek(size_t frame) override
        {
            resetSynth();
            seeking = true;
            sequencer.seek(double(frame) / SampleRate, 1.0 / SampleRate);
            seeking = false;
            return true;
        }
        void setMarkers(Trigger trigger, LoopEnd loopEnd, void *user) override
        {
            sequencer.setTriggerHandler(trigger, user);
            midi.onloopEnd = loopEnd;
            midi.onloopEnd_userData = user;
        }
    };
}

std::unique_ptr<Rampage::MusicCue> Rampage::openMt32Cue(std::shared_ptr<const sdl2re::Mt32Roms> roms,
                                                        std::span<const uint8_t> sequence, const std::string &filename)
{
    auto cue = std::make_unique<Mt32Cue>(std::move(roms));
    if (!cue->load(sequence, filename)) return nullptr;
    return cue;
}
