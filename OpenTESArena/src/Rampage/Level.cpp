#include "Level.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <span>
#include <sstream>
#include <stdexcept>

#include "../Assets/CFAFile.h"
#include "../Assets/COLFile.h"
#include "../Assets/Compression.h"
#include "../Assets/DFAFile.h"
#include "../Assets/IMGFile.h"
#include "components/utilities/Bytes.h"
#include "components/vfs/manager.hpp"

namespace
{
    using Data = std::span<const uint8_t>;

    Buffer<std::byte> readFile(const std::string &name, bool *archived = nullptr)
    {
        Buffer<std::byte> bytes;
        bool inArchive;
        if (!VFS::Manager::get().readCaseInsensitive(name.c_str(), &bytes, &inArchive))
        {
            throw std::runtime_error("Cannot read " + name);
        }
        if (archived != nullptr)
        {
            *archived = inArchive;
        }
        return bytes;
    }

    struct Chunk
    {
        std::string tag;
        Data payload;
    };

    Chunk takeChunk(Data &bytes)
    {
        if (bytes.size() < 6)
        {
            throw std::runtime_error("Incomplete MIF chunk header");
        }
        const size_t size = Bytes::getLE16(bytes.data() + 4);
        if (size > bytes.size() - 6)
        {
            throw std::runtime_error("MIF chunk extends past its container");
        }
        Chunk chunk{std::string(reinterpret_cast<const char *>(bytes.data()), 4), bytes.subspan(6, size)};
        bytes = bytes.subspan(6 + size);
        return chunk;
    }

    std::string readText(Data data)
    {
        return std::string(data.begin(), std::find(data.begin(), data.end(), 0));
    }

    std::vector<uint16_t> readLayer(Data data, int cells)
    {
        const int length = cells * 2;
        if (data.size() <= 2 || Bytes::getLE16(data.data()) != length)
        {
            throw std::runtime_error("Invalid decoded length for opening MIF layer");
        }
        std::vector<uint8_t> bytes(length);
        if (!Compression::decodeType08(data.data() + 2, data.data() + data.size(), Span<uint8_t>(bytes.data(), length)))
        {
            throw std::runtime_error("Incomplete or oversized MIF layer");
        }
        std::vector<uint16_t> words(cells);
        for (int i = 0; i < cells; ++i)
        {
            words[i] = Bytes::getLE16(bytes.data() + 2 * i);
        }
        return words;
    }

    void readMap(Rampage::Level &level)
    {
        const auto file = readFile("GAME.MIF");
        Data bytes(reinterpret_cast<const uint8_t *>(file.begin()), file.getCount());
        const Chunk header = takeChunk(bytes);
        if (header.tag != "MHDR" || header.payload.size() < 25)
        {
            throw std::runtime_error("Missing or short GAME.MIF header");
        }
        const uint8_t *h = header.payload.data();
        level.number = h[18] + 1;
        level.width = Bytes::getLE16(h + 21);
        level.height = Bytes::getLE16(h + 23);
        level.startX = Bytes::getLE16(h + 2) / 128.0;
        level.startY = Bytes::getLE16(h + 10) / 128.0;
        if (level.width < 1 || level.height < 1 || level.width > 128 || level.height > 128 || level.number > h[19] ||
            !level.contains(static_cast<int>(level.startX), static_cast<int>(level.startY)))
        {
            throw std::runtime_error("Invalid opening level or spawn in GAME.MIF");
        }

        // G.EXE reads six-byte LEVL headers and seeks over each preceding payload.
        for (int number = 1; number <= level.number; ++number)
        {
            Chunk record = takeChunk(bytes);
            if (record.tag != "LEVL")
            {
                throw std::runtime_error("Expected a LEVL record in GAME.MIF");
            }
            if (number != level.number)
            {
                continue;
            }
            const int cells = level.width * level.height;
            while (!record.payload.empty())
            {
                const Chunk child = takeChunk(record.payload);
                if (child.tag == "NAME")
                {
                    level.name = readText(child.payload);
                }
                else if (child.tag == "INFO")
                {
                    level.info = readText(child.payload);
                }
                else if (child.tag == "FLOR")
                {
                    level.floors = readLayer(child.payload, cells);
                }
                else if (child.tag == "MAP1")
                {
                    level.walls = readLayer(child.payload, cells);
                }
            }
        }
        if (level.name.empty() || level.info.empty() || level.walls.empty() || level.floors.empty())
        {
            throw std::runtime_error("Opening level lacks its name, INF or map layers");
        }
    }

    void readTiles(const std::string &name, Rampage::Level &level)
    {
        const auto data = readFile(name);
        const int tileBytes = Rampage::TileSize * Rampage::TileSize;
        if (data.getCount() == 0 || data.getCount() % tileBytes != 0 ||
            (name.ends_with(".IMG") && data.getCount() != tileBytes))
        {
            throw std::runtime_error("Invalid surface texture " + name);
        }
        for (int pos = 0; pos < data.getCount(); pos += tileBytes)
        {
            auto &tile = level.tiles.emplace_back();
            std::memcpy(tile.data(), data.begin() + pos, tile.size());
        }
    }

    Rampage::Sprite readSprite(const std::string &name)
    {
        const auto copy = [](int width, int height, const uint8_t *pixels) -> Rampage::Sprite {
            return {width, height, std::vector<uint8_t>(pixels, pixels + width * height)};
        };
        if (name.ends_with(".IMG"))
        {
            IMGFile img;
            if (img.init(name.c_str()))
            {
                return copy(img.getWidth(), img.getHeight(), img.getPixels());
            }
        }
        else if (name.ends_with(".CFA"))
        {
            CFAFile cfa;
            if (cfa.init(name.c_str(), true))
            {
                return copy(cfa.getWidth(), cfa.getHeight(), cfa.getPixels(0));
            }
        }
        else if (name.ends_with(".DFA"))
        {
            DFAFile dfa;
            if (dfa.init(name.c_str(), true))
            {
                return copy(dfa.getWidth(), dfa.getHeight(), dfa.getPixels(0));
            }
        }
        throw std::runtime_error("Cannot decode opening-level sprite " + name);
    }

    void readActorAnimation(Rampage::Level &level, Rampage::ActorDefinition &def, const std::string &name,
                            const char *stateName, bool loop, int singleFrame = -1)
    {
        CFAFile cfa;
        if (!cfa.init(name.c_str()) || singleFrame >= cfa.getImageCount())
        {
            throw std::runtime_error("Invalid actor animation " + name);
        }
        const int count = singleFrame < 0 ? cfa.getImageCount() : 1;
        const int state = def.animation.addState(stateName, count * Rampage::ActorSystem::Tick, loop);
        const int list = def.animation.addKeyframeList(state, false);
        const int w = cfa.getWidth(), h = cfa.getHeight();
        for (int i = 0; i < count; ++i)
        {
            const int frame = singleFrame < 0 ? i : singleFrame;
            if (def.animation.addKeyframe(list, TextureAsset(name, frame), w / 128.0, h / 128.0) < 0)
            {
                throw std::runtime_error("Too many actor keyframes in " + name);
            }
            const uint8_t *pixels = cfa.getPixels(frame);
            def.sprites.push_back(static_cast<int>(level.sprites.size()));
            level.sprites.push_back({w, h, std::vector<uint8_t>(pixels, pixels + w * h)});
        }
    }

    void readDefinitions(Rampage::Level &level)
    {
        bool archived;
        const auto file = readFile(level.info, &archived);
        std::string text(reinterpret_cast<const char *>(file.begin()), file.getCount());
        if (archived)
        {
            constexpr uint8_t key[] = {0xEA, 0x7B, 0x4E, 0xBD, 0x19, 0xC9, 0x38, 0x99};
            for (size_t i = 0; i < text.size(); ++i)
            {
                text[i] ^= static_cast<uint8_t>(i + key[i % 8]);
            }
        }

        std::istringstream lines(text);
        std::string line, section;
        std::vector<std::string> flatNames;
        std::array<int, 64> itemFlats;
        itemFlats.fill(-1);
        for (; std::getline(lines, line);)
        {
            std::istringstream tokens(line);
            std::string word;
            if (!(tokens >> word) || word.front() == '#')
            {
                continue;
            }
            std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) { return std::toupper(c); });
            if (word.front() == '@')
            {
                section = word;
                continue;
            }
            if (word.front() == '*')
            {
                if (word == "*CEILING")
                {
                    level.ceiling = static_cast<int>(level.tiles.size());
                }
                else if (word == "*LEVELUP" || word == "*LEVELDOWN")
                {
                    int &stairs = word == "*LEVELUP" ? level.stairsUp : level.stairsDown;
                    stairs = static_cast<int>(level.tiles.size());
                }
                else if (word == "*ITEM" && section == "@FLATS")
                {
                    int item;
                    if (tokens >> item && item >= 0 && item < static_cast<int>(itemFlats.size()))
                    {
                        itemFlats[item] = static_cast<int>(flatNames.size());
                    }
                }
                continue;
            }
            if (section == "@FLOORS" || section == "@WALLS")
            {
                readTiles(word, level);
            }
            else if (section == "@FLATS")
            {
                flatNames.emplace_back(word.front() == '-' ? word.substr(1) : word);
                bool solid = false;
                for (std::string modifier; tokens >> modifier && modifier.front() != '#';)
                {
                    if (modifier.starts_with("F:") || modifier.starts_with("f:"))
                    {
                        int flags = 0;
                        std::istringstream(modifier.substr(2)) >> flags;
                        solid = (flags & 1) != 0;
                    }
                }
                level.solidFlats.push_back(solid);
            }
            else if (section == "@SOUND")
            {
                int id;
                if (tokens >> id && id >= 0 && id < static_cast<int>(level.sounds.size()))
                {
                    level.sounds[id] = word;
                }
            }
        }
        if (level.ceiling < 0 || level.ceiling >= static_cast<int>(level.tiles.size()))
        {
            throw std::runtime_error("No ceiling texture in " + level.info);
        }

        level.sprites.resize(flatNames.size());
        // G.EXE 16b6 matches MAP1 flats against INF items 12..18. Floor one uses the first two.
        for (int type = 0; type < static_cast<int>(level.actors.definitions.size()); ++type)
        {
            const int flat = itemFlats[12 + type];
            if (flat < 0)
            {
                continue;
            }
            if (flat + 1 >= static_cast<int>(flatNames.size()))
            {
                throw std::runtime_error("Missing enemy or explosion flat in " + level.info);
            }
            auto &def = level.actors.definitions[type];
            const int portrait = itemFlats[42 + type];
            if (portrait >= 0)
            {
                def.targetPortrait = flatNames.at(portrait);
            }
            def.animation.init("Live");
            readActorAnimation(level, def, flatNames[flat], "Live", true);
            if (def.animation.keyframeCount != (type == 0 ? 6 : 11))
            {
                throw std::runtime_error("Unexpected frame count in " + flatNames[flat]);
            }
            readActorAnimation(level, def, flatNames[flat + 1], "Explosion", false);
            if (itemFlats[50] >= 0)
            {
                readActorAnimation(level, def, flatNames.at(itemFlats[50]), "Debris", false, type);
            }
            def.animation.populateLinearizedIndices();
        }
        for (int y = 0; y < level.height; ++y)
        {
            for (int x = 0; x < level.width; ++x)
            {
                const int cell = y * level.width + x;
                const int wall = level.wallTexture(x, y);
                if (wall >= static_cast<int>(level.tiles.size()) || (level.floors[cell] >> 8) >= level.tiles.size())
                {
                    throw std::runtime_error("MIF surface index outside " + level.info);
                }
                if (level.isDoor(x, y))
                {
                    if (wall < 0) throw std::runtime_error("Missing door texture in " + level.info);
                    level.doors.try_emplace(cell, x, y, level.walls[cell]);
                }
                if ((level.walls[cell] >> 12) != 8)
                {
                    continue;
                }
                const size_t index = level.walls[cell] & 0xFF;
                if (index >= flatNames.size())
                {
                    throw std::runtime_error("MIF flat index outside " + level.info);
                }
                if ((level.walls[cell] >> 8) == 0x80 &&
                    (static_cast<int>(index) == itemFlats[12] || static_cast<int>(index) == itemFlats[13]))
                {
                    const auto type = static_cast<int>(index) == itemFlats[12] ? Rampage::ActorType::Skimmer : Rampage::ActorType::Seeker;
                    level.actors.spawn(type, x, y);
                    continue;
                }
                level.placements.push_back({x, y, static_cast<int>(index)});
                auto &sprite = level.sprites[index];
                if (sprite.pixels.empty())
                {
                    sprite = readSprite(flatNames[index]);
                }
            }
        }
    }
} // namespace

Rampage::Door::Door(int x, int z, uint16_t mapWord)
{
    // G.EXE cddc reads motion from bits 6..7, closing from bit 8 and the frame from bits 9..11.
    type = static_cast<ArenaDoorType>((mapWord >> 6) & 3);
    const int frame = (mapWord >> 9) & LastFrame;
    using State = VoxelDoorAnimationStateType;
    State state = State::Closed;
    if (frame > 0)
    {
        state = (mapWord & 0x100) ? State::Closing : (frame == LastFrame ? State::Open : State::Opening);
    }
    init(x, 0, z, 1.0 / (LastFrame * ActorSystem::Tick), static_cast<double>(frame) / LastFrame, state);
}

int Rampage::Door::frame() const
{
    return static_cast<int>(std::lround(percentOpen * LastFrame));
}

bool Rampage::Level::contains(int x, int y) const
{
    return x >= 0 && y >= 0 && x < width && y < height;
}

int Rampage::Level::wallTexture(int x, int y) const
{
    const uint16_t word = walls[y * width + x];
    if (word == 0 || (word >> 12) == 8)
    {
        return -1;
    }
    if ((word >> 12) == 0xB)
    {
        return (word & 0x3F) - 1;
    }
    return (word & 0xFF) - 1;
}

bool Rampage::Level::isDoor(int x, int y) const
{
    return contains(x, y) && (walls[y * width + x] >> 12) == 0xB;
}

bool Rampage::Level::blocksActor(int x, int y) const
{
    if (!contains(x, y))
    {
        return true;
    }
    const int cell = y * width + x;
    if (isDoor(x, y) ? doors.at(cell).stateType == VoxelDoorAnimationStateType::Closed : wallTexture(x, y) >= 0)
    {
        return true;
    }
    const int floorFlat = (floors[cell] & 0xFF) - 1;
    if (floorFlat >= 0 && floorFlat < static_cast<int>(solidFlats.size()) && solidFlats[floorFlat])
    {
        return true;
    }
    const uint16_t word = walls[cell];
    return (word >> 12) == 8 && (word & 0xFF) < solidFlats.size() && solidFlats[word & 0xFF];
}

Rampage::Level Rampage::loadOpeningLevel()
{
    Level level;
    readMap(level);
    readDefinitions(level);
    COLFile palette;
    if (!palette.init("BITENG.COL"))
    {
        throw std::runtime_error("Cannot load BITENG.COL");
    }
    level.palette = palette.getPalette();
    return level;
}
