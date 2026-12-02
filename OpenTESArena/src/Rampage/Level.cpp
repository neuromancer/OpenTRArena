#include "Level.h"

#include <algorithm>
#include <cctype>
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
                else if (word == "*DOOR" && section == "@WALLS")
                {
                    int type;
                    if (tokens >> type && type >= 0 && type < 4)
                    {
                        level.doorTypes.emplace(static_cast<int>(level.tiles.size()), type);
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
                if ((level.walls[cell] >> 12) != 8)
                {
                    continue;
                }
                const size_t index = level.walls[cell] & 0xFF;
                if (index >= flatNames.size())
                {
                    throw std::runtime_error("MIF flat index outside " + level.info);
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
