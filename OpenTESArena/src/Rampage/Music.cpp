#include "Music.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string_view>

#include <adlmidi.h>

#include "components/debug/Debug.h"
#include "components/utilities/Bytes.h"
#include "components/vfs/manager.hpp"

namespace
{
    constexpr int SampleRate = 48000;
    using Player = std::unique_ptr<ADL_MIDIPlayer, decltype(&adl_close)>;

    // Miles AdLib bank directory entries are (program, bank, LE32 offset).
    // Each retail patch is a 14-byte record for a pair of OPL2 operators.
    bool loadInstruments(ADL_MIDIPlayer *player)
    {
        Buffer<std::byte> file;
        if (!VFS::Manager::get().readCaseInsensitive("SAMPLE.AD", &file))
        {
            return false;
        }
        const auto *data = reinterpret_cast<const uint8_t *>(file.begin());
        const size_t size = file.getCount();
        for (size_t pos = 0; pos + 2 <= size; pos += 6)
        {
            const uint8_t program = data[pos], bank = data[pos + 1];
            if (program == 0xFF && bank == 0xFF)
            {
                return pos > 0;
            }
            if (size - pos < 6 || program > 127 || bank > 127)
            {
                return false;
            }
            const size_t offset = Bytes::getLE32(data + pos + 2);
            if (offset > size || size - offset < 14 || Bytes::getLE16(data + offset) != 14)
            {
                return false;
            }
            const uint8_t *patch = data + offset + 2;
            ADL_Instrument instrument{};
            instrument.version = ADLMIDI_InstrumentVersion;
            const bool percussion = bank == 127;
            if (percussion)
            {
                instrument.percussion_key_number = patch[0];
            }
            else
            {
                instrument.note_offset1 = static_cast<int8_t>(patch[0]);
            }
            // Miles stores the modulator first. libADLMIDI stores the carrier first.
            instrument.operators[1] = {patch[1], patch[2], patch[3], patch[4], patch[5]};
            instrument.fb_conn1_C0 = patch[6] & 0x0F;
            instrument.operators[0] = {patch[7], patch[8], patch[9], patch[10], patch[11]};
            const ADL_BankId id{static_cast<uint8_t>(percussion), 0, static_cast<uint8_t>(percussion ? 0 : bank)};
            ADL_Bank target;
            if (adl_getBank(player, &id, ADLMIDI_Bank_Create, &target) < 0 ||
                adl_setInstrument(player, &target, program, &instrument) < 0)
            {
                return false;
            }
        }
        return false;
    }

    class AdLibSong final : public MidiSong
    {
        Player player;

    public:
        explicit AdLibSong(Player player) : player(std::move(player)) {}

        void getFormat(int *sampleRate) override { *sampleRate = SampleRate; }

        size_t read(char *buffer, size_t frames) override
        {
            const int count = static_cast<int>(std::min<size_t>(frames, std::numeric_limits<int>::max() / 2));
            const int samples = adl_play(player.get(), count * 2, reinterpret_cast<short *>(buffer));
            return std::max(samples, 0) / 2;
        }

        bool setLoop(bool loop) override
        {
            adl_setLoopEnabled(player.get(), loop);
            return true;
        }

        bool seek(size_t frame) override
        {
            adl_positionSeek(player.get(), static_cast<double>(frame) / SampleRate);
            return true;
        }
    };
}

void Rampage::AdLibDevice::init()
{
    sInstance = std::make_unique<AdLibDevice>();
}

MidiSongPtr Rampage::AdLibDevice::open(const std::string &name)
{
    Buffer<std::byte> sequence;
    if (!VFS::Manager::get().readCaseInsensitive(name.c_str(), &sequence))
    {
        return nullptr;
    }
    Player player(adl_init(SampleRate), adl_close);
    if (!player || adl_switchEmulator(player.get(), ADLMIDI_EMU_YMFM_OPL2) < 0)
    {
        return nullptr;
    }
    adl_setNumChips(player.get(), 1);
    adl_setVolumeRangeModel(player.get(), ADLMIDI_VolumeModel_AIL);
    adl_setAutoArpeggio(player.get(), 0);
    if (!loadInstruments(player.get()))
    {
        DebugLogWarning("Could not load AdLib instruments from SAMPLE.AD.");
        return nullptr;
    }
    if (adl_openData(player.get(), sequence.begin(), sequence.getCount()) < 0)
    {
        DebugLogWarning(name + ": " + adl_errorInfo(player.get()));
        return nullptr;
    }
    return std::make_unique<AdLibSong>(std::move(player));
}

std::string Rampage::explorationMusic(int levelNumber)
{
    // Retail floor table at DS:02A1 (one-based floors).
    constexpr std::string_view cues = "12345612345612345612345612345617";
    return "WALK_" + std::string(1, cues.at(levelNumber - 1)) + ".XFM";
}
