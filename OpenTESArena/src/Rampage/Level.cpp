#include "Level.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <span>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "../Assets/CFAFile.h"
#include "../Assets/COLFile.h"
#include "../Assets/Compression.h"
#include "../Assets/DFAFile.h"
#include "../Assets/IMGFile.h"
#include "../Assets/INFFile.h"
#include "../Math/MathUtils.h"
#include "../Utilities/Platform.h"
#include "components/utilities/Bytes.h"
#include "components/utilities/ObjFile.h"
#include "components/vfs/manager.hpp"

namespace
{
    using Data = std::span<const uint8_t>;

    Buffer<std::byte> readFile(const std::string &name)
    {
        Buffer<std::byte> bytes;
        if (!VFS::Manager::get().readCaseInsensitive(name.c_str(), &bytes))
        {
            throw std::runtime_error("Cannot read " + name);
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
            throw std::runtime_error("Invalid decoded length for MIF layer");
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

    void readMap(Rampage::Level &level, std::optional<int> requested)
    {
        const auto file = readFile(level.edition == Rampage::Edition::Demo ? "DEMO.MIF" : "GAME.MIF");
        Data bytes(reinterpret_cast<const uint8_t *>(file.begin()), file.getCount());
        const Chunk header = takeChunk(bytes);
        if (header.tag != "MHDR" || header.payload.size() < 25)
        {
            throw std::runtime_error("Missing or short MIF header");
        }
        const uint8_t *h = header.payload.data();
        const int startFloor = h[18] + 1;
        level.number = requested.value_or(startFloor);
        if (level.edition == Rampage::Edition::Demo && level.number != startFloor)
            throw std::runtime_error("The demo only contains floor " + std::to_string(startFloor));
        level.floorCount = h[19];
        level.width = Bytes::getLE16(h + 21);
        level.height = Bytes::getLE16(h + 23);
        level.startX = Bytes::getLE16(h + 2) / 128.0;
        level.startY = Bytes::getLE16(h + 10) / 128.0;
        if (level.width < 1 || level.height < 1 || level.width > 128 || level.height > 128 ||
            level.number < 1 || level.number > level.floorCount ||
            !level.contains(static_cast<int>(level.startX), static_cast<int>(level.startY)))
        {
            throw std::runtime_error("Invalid level or spawn in MIF");
        }

        // G.EXE reads six-byte LEVL headers and seeks over each preceding payload.
        for (int number = 1; number <= level.number; ++number)
        {
            Chunk record = takeChunk(bytes);
            if (record.tag != "LEVL")
            {
                throw std::runtime_error("Expected a LEVL record in MIF");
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
            throw std::runtime_error("Level lacks its name, INF or map layers");
        }
    }

    void readTiles(const std::string &name, Rampage::Level &level, Rampage::Tile &scratch)
    {
        const auto data = readFile(name);
        const int tileBytes = Rampage::TileSize * Rampage::TileSize;
        if (data.getCount() == 0 || (name.ends_with(".SET") && data.getCount() % tileBytes != 0))
        {
            throw std::runtime_error("Invalid surface texture " + name);
        }
        for (int pos = 0; pos < data.getCount(); pos += tileBytes)
        {
            // Retail f1ce reads 4096-byte blocks into one scratch tile. Two retail IMGs end mid-block.
            const int count = std::min(tileBytes, data.getCount() - pos);
            std::memcpy(scratch.data(), data.begin() + pos, count);
            level.tiles.push_back(scratch);
        }
    }

    Rampage::Sprite copySprite(int width, int height, const uint8_t *pixels)
    {
        return {width, height, std::vector<uint8_t>(pixels, pixels + width * height)};
    }

    void readFlat(Rampage::Level &level, int index, const std::vector<std::string> &names)
    {
        auto &flat = level.flats.at(index);
        if (flat.frameCount > 0) return;
        const auto &name = names[index];
        flat.firstSprite = static_cast<int>(level.sprites.size());
        const auto animation = [&](auto &file) {
            if (file.init(name.c_str()))
                for (int i = 0; i < file.getImageCount(); ++i)
                    level.sprites.push_back(copySprite(file.getWidth(), file.getHeight(), file.getPixels(i)));
        };
        if (name.ends_with(".IMG"))
        {
            IMGFile img;
            if (img.init(name.c_str()))
                level.sprites.push_back(copySprite(img.getWidth(), img.getHeight(), img.getPixels()));
        }
        else if (name.ends_with(".CFA"))
        {
            CFAFile cfa;
            animation(cfa);
        }
        else if (name.ends_with(".DFA"))
        {
            DFAFile dfa;
            animation(dfa);
        }
        flat.frameCount = static_cast<int>(level.sprites.size()) - flat.firstSprite;
        if (flat.frameCount == 0) throw std::runtime_error("Cannot decode sprite " + name);
    }

    int readActorAnimation(Rampage::Level &level, Rampage::ActorArt &def, const std::string &name,
                           const char *stateName, bool loop, int expectedFrames = 0, int state = -1, int singleFrame = -1)
    {
        CFAFile cfa;
        if (!cfa.init(name.c_str()) || cfa.getImageCount() <= 0 || singleFrame >= cfa.getImageCount() ||
            (expectedFrames > 0 && cfa.getImageCount() != expectedFrames))
        {
            throw std::runtime_error("Invalid actor animation " + name);
        }
        const int count = singleFrame < 0 ? cfa.getImageCount() : 1;
        if (state < 0) state = def.animation.addState(stateName, count * Rampage::ActorSystem::Tick, loop);
        const int list = def.animation.addKeyframeList(state, false);
        const int w = cfa.getWidth(), h = cfa.getHeight();
        for (int i = 0; i < count; ++i)
        {
            const int frame = singleFrame < 0 ? i : singleFrame;
            const int keyframe = def.animation.addKeyframe(list, w / 128.0, h / 128.0);
            if (keyframe < 0)
            {
                throw std::runtime_error("Too many actor keyframes in " + name);
            }
            def.animation.addKeyframeTexture(keyframe, TextureAsset(name, frame));
            level.sprites.push_back(copySprite(w, h, cfa.getPixels(frame)));
        }
        return state;
    }

    void readDefinitions(Rampage::Level &level)
    {
        std::string text;
        if (!INFFile::tryReadText(level.info.c_str(), text))
            throw std::runtime_error("Cannot read " + level.info);

        std::istringstream lines(std::move(text));
        std::string line, section;
        std::vector<std::string> flatNames;
        Rampage::Tile scratch{};
        auto &itemFlats = level.itemFlats;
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
                    int height, scale;
                    if (tokens >> height && height > 32) level.ceilingUnits = height;
                    if (tokens >> scale && scale >= 32) level.boxScale = scale;
                }
                else if (word == "*LEVELUP" || word == "*LEVELDOWN")
                {
                    int &stairs = word == "*LEVELUP" ? level.stairsUp : level.stairsDown;
                    stairs = static_cast<int>(level.tiles.size());
                }
                else if (word == "*BOXSIDE" || word == "*BOXCAP")
                {
                    auto &textures = word == "*BOXSIDE" ? level.boxSides : level.boxCaps;
                    int id;
                    if (tokens >> id && id >= 0 && id < static_cast<int>(textures.size()))
                    {
                        textures[id] = static_cast<int>(level.tiles.size());
                    }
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
                readTiles(word, level, scratch);
            }
            else if (section == "@FLATS")
            {
                flatNames.emplace_back(word.front() == '-' ? word.substr(1) : word);
                auto &flat = level.flats.emplace_back();
                int yOffset = 0;
                for (std::string modifier; tokens >> modifier && modifier.front() != '#';)
                {
                    if (modifier.size() < 3 || modifier[1] != ':') continue;
                    std::istringstream value(modifier.substr(2));
                    switch (std::toupper(static_cast<unsigned char>(modifier.front())))
                    {
                    case 'F': value >> flat.flags; break;
                    case 'Y': value >> yOffset; break;
                    case 'H': value >> flat.threshold; break;
                    case 'N': value >> flat.debris; break;
                    case 'S': value >> flat.sound; break;
                    }
                }
                const bool ceilingMounted = (flat.flags & 0x20) != 0;
                // Retail draws furniture over the floor. A depth-tested sprite must sit on its support.
                if (flat.solid() && !ceilingMounted) yOffset = std::min(yOffset, 0);
                flat.elevation = ((ceilingMounted ? level.ceilingUnits : 0) - yOffset) / 100.0;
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

        const int accessCard = itemFlats[static_cast<int>(Rampage::Pickup::AccessCard)];
        if (level.number <= level.actors.stats.accessThrough && accessCard >= 0)
        {
            std::replace(level.walls.begin(), level.walls.end(), uint16_t(0x8000 | accessCard), uint16_t(0));
        }
        // G.EXE 16b6 matches MAP1 flats against INF items 12..18.
        for (int type = 0; type < static_cast<int>(level.actors.definitions.size()); ++type)
        {
            const int flat = itemFlats[12 + type];
            if (flat < 0)
            {
                continue;
            }
            const auto enemy = static_cast<Rampage::ActorType>(type);
            const bool node = enemy == Rampage::ActorType::MetaNode;
            const bool humanoid = enemy >= Rampage::ActorType::Terminator && !node;
            const bool infiltrator = enemy == Rampage::ActorType::Infiltrator;
            auto &def = level.actors.definitions[type];
            const int portrait = itemFlats[42 + type];
            if (portrait >= 0)
            {
                def.targetPortrait = flatNames.at(portrait);
            }
            const auto walk = [&](Rampage::ActorArt &art, int first) {
                art.animation.init("Live");
                art.firstSprite = static_cast<int>(level.sprites.size());
                const int count = node || enemy == Rampage::ActorType::Skimmer ? 6 : 11;
                const int state = readActorAnimation(level, art, flatNames.at(first), "Live", true, count);
                for (int i = 1; humanoid && i < 5; ++i)
                    readActorAnimation(level, art, flatNames.at(first + i), "Live", true, count, state);
            };
            const auto action = [&](Rampage::ActorArt &art, int index) {
                art.actionState = readActorAnimation(level, art, flatNames.at(index), "Action", false, node ? 6 : 10);
            };
            walk(def, flat);
            const int death = infiltrator ? 12 : humanoid ? 6 : node ? 2 : 1;
            readActorAnimation(level, def, flatNames.at(flat + death), "Explosion", false);
            if (itemFlats[50] >= 0)
            {
                readActorAnimation(level, def, flatNames.at(itemFlats[50]), "Debris", false, 0, -1, type);
            }
            if (humanoid || node) action(def, flat + (node ? 1 : 5));
            if (node)
            {
                readFlat(level, flat + 3, flatNames);
                readFlat(level, flat + 4, flatNames);
            }
            def.animation.populateLinearizedIndices();
            if (infiltrator)
            {
                auto &art = *(def.exposed = std::make_unique<Rampage::ActorArt>());
                walk(art, flat + 6);
                action(art, flat + 11);
                art.animation.populateLinearizedIndices();
                for (int frame = 0; frame < static_cast<int>(def.exposedFallFrames.size()); ++frame)
                {
                    const int index = art.animation.getLinearizedKeyframeIndex(art.actionState, 0, frame);
                    const auto &sprite = level.sprites[art.firstSprite + index];
                    const auto opaque = [](uint8_t pixel) { return pixel != 0; };
                    const auto first = std::find_if(sprite.pixels.begin(), sprite.pixels.end(), opaque);
                    if (first == sprite.pixels.end()) continue;
                    const auto last = std::find_if(sprite.pixels.rbegin(), sprite.pixels.rend(), opaque);
                    const int topPadding = static_cast<int>(first - sprite.pixels.begin()) / sprite.width;
                    const int bottomPadding = static_cast<int>(last - sprite.pixels.rbegin()) / sprite.width;
                    def.exposedFallFrames[frame] = {bottomPadding, sprite.height - topPadding - bottomPadding};
                }
            }
            const int ammo = Rampage::Enemies[type].ammoDrop;
            if (ammo && itemFlats[ammo] >= 0) readFlat(level, itemFlats[ammo], flatNames);
        }
        // The three variations of sparks, automatic fire and M-30 impacts are consecutive INF entries.
        for (const int item : {40, 41, 49})
            if (itemFlats[item] >= 0)
                for (int i = 0; i < 3; ++i) readFlat(level, itemFlats[item] + i, flatNames);
        const int tileCount = static_cast<int>(level.tiles.size());
        const auto place = [&](int x, int y, int index, double base, bool floorLayer) {
            if (index >= static_cast<int>(flatNames.size()))
                throw std::runtime_error("MIF flat index outside " + level.info);
            readFlat(level, index, flatNames);
            const auto &flat = level.flats[index];
            double scale = flat.scale();
            if (!floorLayer && flatNames[index].starts_with("FOUNT") && flatNames[index].ends_with(".DFA"))
            {
                // The Arboretum places basins wider than a cell against walls and in side-by-side pairs.
                const uint16_t marker = level.walls[y * level.width + x];
                const auto wallOrBasin = [&](int cx, int cy) {
                    return level.contains(cx, cy) && (level.wallType(cx, cy) == ArenaVoxelType::Wall ||
                        level.walls[cy * level.width + cx] == marker);
                };
                if (wallOrBasin(x - 1, y) || wallOrBasin(x + 1, y) || wallOrBasin(x, y - 1) || wallOrBasin(x, y + 1))
                {
                    const double width = level.sprites[flat.firstSprite].width;
                    scale = std::min(scale, Rampage::ActorSystem::Units / width);
                }
            }
            level.placements.push_back({x, y, index, base + flat.elevation, floorLayer, scale});
            if (flat.threshold > 0)
            {
                readFlat(level, index + 1, flatNames);
                if (flat.debris > 0) readFlat(level, flat.debris, flatNames);
            }
        };
        for (int y = 0; y < level.height; ++y)
        {
            for (int x = 0; x < level.width; ++x)
            {
                const int cell = y * level.width + x;
                const int wall = level.wallTexture(x, y);
                const auto type = level.wallType(x, y);
                if (wall >= tileCount || (level.floors[cell] >> 8) >= tileCount ||
                    (type == ArenaVoxelType::Raised && level.platform(x, y).cap >= tileCount))
                {
                    throw std::runtime_error("MIF surface index outside " + level.info);
                }
                if (type == ArenaVoxelType::Door)
                {
                    if (wall < 0) throw std::runtime_error("Missing door texture in " + level.info);
                    level.doors.try_emplace(cell, level, x, y);
                }
                const int floorFlat = level.floors[cell] & 0xFF;
                if (floorFlat != 0)
                {
                    // Retail d0d1 decrements the FLOR index only on positive MAP1 words.
                    if (type == ArenaVoxelType::Raised || type == ArenaVoxelType::Wall)
                    {
                        const double top = type == ArenaVoxelType::Raised ? level.platform(x, y).top : level.ceilingUnits / 100.0;
                        place(x, y, floorFlat - 1, top, true);
                    }
                    else place(x, y, floorFlat, 0.0, true);
                }
                if ((level.walls[cell] >> 12) != 8) continue;
                const int flat = level.walls[cell] & 255;
                if ((level.walls[cell] >> 8) == 0x80 && flat < static_cast<int>(level.flats.size()))
                {
                    // 127b uses S as a light strength only on indestructible MAP1 flats.
                    const auto &def = level.flats[flat];
                    if (def.threshold == 0 && def.sound > 0 && def.sound <= 255 && level.lights.size() < 256)
                        level.lights.push_back({{x * 128 + 64, y * 128 + 64}, def.sound * 160});
                }
                if (const auto enemy = level.enemySpawnAt(cell))
                    level.actors.spawn(*enemy, x, y, level.edition);
                else
                    place(x, y, level.walls[cell] & 0xFF, 0.0, false);
            }
        }
    }

    bool movementMaskBlocks(const Rampage::Level &level, int cell, int col, int row)
    {
        const uint16_t word = level.walls[cell];
        if ((word >> 12) == 0xD)
        {
            const int center = (word & 0x100) ? 15 - row : row;
            return std::abs(col - center) <= 3; // DS:a598/a698.
        }
        // fc02 selects the 16x16 furniture mask at DS:a498 for solid MAP1 flats.
        // Its radius is four samples around (7.5, 7.5).
        if ((word & 0xF200) != 0x8000) return false;
        const size_t flat = word & 0xFF;
        return flat < level.flats.size() && level.flats[flat].solid() &&
               std::abs(2 * col - 15) + std::abs(2 * row - 15) <= 8 && !level.enemySpawnAt(cell);
    }

    bool hasOpenBase(const Rampage::Level &level, uint16_t word, const Rampage::RaisedPlatform &box)
    {
        const size_t side = level.boxSides[word & 15];
        if (side >= level.tiles.size()) return false;
        // The last row of the mapped side distinguishes table legs from a solid riser.
        const int row = static_cast<int>(box.vBottom * Rampage::TileSize) - 1;
        const auto base = level.tiles[side].begin() + row * Rampage::TileSize;
        return std::count(base, base + Rampage::TileSize, 0) > Rampage::TileSize / 2;
    }
} // namespace

Rampage::Door::Door(const Level &level, int x, int z)
{
    // MAP1 encodes the motion. The jambs define the door plane, with room for the leaf to swing on its back side.
    const auto isJamb = [&](int cx, int cz) {
        if (!level.contains(cx, cz)) return true;
        const auto voxel = level.wallType(cx, cz);
        return voxel == ArenaVoxelType::Wall || voxel == ArenaVoxelType::TransparentWall || voxel == ArenaVoxelType::Diagonal;
    };
    const bool positiveX = isJamb(x + 1, z), positiveZ = isJamb(x, z + 1);
    const int jambsX = isJamb(x - 1, z) + positiveX, jambsZ = isJamb(x, z - 1) + positiveZ;
    if (jambsX >= jambsZ)
        facing = positiveZ ? VoxelFacing2D::PositiveZ : VoxelFacing2D::NegativeZ;
    else
        facing = positiveX ? VoxelFacing2D::PositiveX : VoxelFacing2D::NegativeX;

    // G.EXE cddc reads motion from bits 6..7, closing from bit 8 and the frame from bits 9..11.
    const uint16_t mapWord = level.walls[z * level.width + x];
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
    return MathUtils::roundToInt(percentOpen * LastFrame);
}

bool Rampage::Level::contains(int x, int y) const
{
    return x >= 0 && y >= 0 && x < width && y < height;
}

ArenaVoxelType Rampage::Level::wallType(int x, int y) const
{
    const uint16_t word = walls[y * width + x];
    if (word == 0) return ArenaVoxelType::None;
    if (!(word & 0x8000)) return (word >> 8) == (word & 0xFF) ? ArenaVoxelType::Wall : ArenaVoxelType::Raised;
    switch (word >> 12)
    {
    case 9: return ArenaVoxelType::TransparentWall;
    case 0xA: return ArenaVoxelType::Edge;
    case 0xB: return ArenaVoxelType::Door;
    case 0xD: return ArenaVoxelType::Diagonal;
    default: return ArenaVoxelType::None; // Includes MAP1 flats.
    }
}

int Rampage::Level::wallTexture(int x, int y) const
{
    const uint16_t word = walls[y * width + x];
    switch (wallType(x, y))
    {
    case ArenaVoxelType::None: return -1;
    case ArenaVoxelType::Raised: return boxSides[word & 15];
    case ArenaVoxelType::Wall: return (word & 0xFF) - 1;
    default: return (word & 0x3F) - 1;
    }
}

std::array<Double2, 2> Rampage::Level::edgeEndpoints(int x, int y, int direction)
{
    // DS:9742 stores the endpoints in north, east, south, west order.
    constexpr Double2 corners[] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    const Double2 origin(x, y);
    return {origin + corners[direction], origin + corners[(direction + 1) & 3]};
}

std::array<Double2, 2> Rampage::Level::diagonalEndpoints(int x, int y) const
{
    // Both retail orientations (ceb1, d318) use the same textured edges as Arena's meshes.
    static const auto edges = [] {
        std::filesystem::path data = std::filesystem::path(Platform::getBasePath()) / "data";
        if (!std::filesystem::exists(data / "meshes/DiagonalType1.obj")) data = data.parent_path() / "../data";
        std::array<std::array<Double2, 2>, 2> result;
        for (int i = 0; i < 2; ++i)
        {
            const auto file = data / "meshes" / ("DiagonalType" + std::to_string(i + 1) + ".obj");
            ObjFile mesh;
            if (!mesh.init(file.string().c_str()) || mesh.vertices.size() != 4)
                throw std::runtime_error("Cannot load diagonal wall mesh: " + file.string());
            const auto &a = mesh.vertices.front(), &b = mesh.vertices.back();
            result[i] = {Double2(a.positionX, a.positionZ), Double2(b.positionX, b.positionZ)};
        }
        return result;
    }();
    const auto &edge = edges[(walls[y * width + x] >> 8) & 1];
    const Double2 origin(x, y);
    return {origin + edge[0], origin + edge[1]};
}

bool Rampage::Level::blocksMovementMask(Int2 position, bool enemy) const
{
    // At standing height f6e3 samples MAP1. fb5c stamps the surrounding 16x16
    // masks 11 samples apart for the player, 13 for a moving enemy.
    const int cellX = position.x >> 7, cellY = position.y >> 7;
    const int sampleX = (position.x & 127) >> 3, sampleY = (position.y & 127) >> 3;
    const int stride = enemy ? 13 : 11;
    for (int dy = -1; dy <= 1; ++dy)
    {
        const int row = sampleY - dy * stride;
        if (row < 0 || row >= 16) continue;
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int col = sampleX - dx * stride;
            const int x = cellX + dx, y = cellY + dy;
            if (col >= 0 && col < 16 && contains(x, y) && movementMaskBlocks(*this, y * width + x, col, row))
                return true;
        }
    }
    return false;
}

bool Rampage::Level::crossesDiagonal(Double2 start, Double2 end) const
{
    const int minX = std::max(0, MathUtils::floorToInt(std::min(start.x, end.x)));
    const int minY = std::max(0, MathUtils::floorToInt(std::min(start.y, end.y)));
    const int maxX = std::min(width - 1, static_cast<int>(std::max(start.x, end.x)));
    const int maxY = std::min(height - 1, static_cast<int>(std::max(start.y, end.y)));
    for (int y = minY; y <= maxY; ++y)
        for (int x = minX; x <= maxX; ++x)
            if (wallType(x, y) == ArenaVoxelType::Diagonal)
            {
                const auto [a, b] = diagonalEndpoints(x, y);
                if (MathUtils::lineSegmentIntersection(start, end, a, b)) return true;
            }
    return false;
}

Rampage::RaisedPlatform Rampage::Level::platform(uint16_t word) const
{
    // Retail cedd uses the same raised-box fields as Arena. Default ceiling height is 100 units.
    constexpr int heights[] = {0, 12, 25, 37, 50, 62, 75, 87};
    constexpr int depths[] = {6, 13, 19, 25, 31, 38, 44, 50, 56, 63, 69, 75, 81, 88, 94, 100};
    const int heightIndex = (word >> 8) & 7, depthIndex = (word >> 11) & 15;
    const int base = heights[heightIndex] * boxScale / 256;
    const int top = base + depths[depthIndex] * boxScale / 256;
    // cf11 uses eight texture rows per base step and four per thickness step, independent of boxScale.
    const int bottomRow = TileSize - 8 * heightIndex;
    const int topRow = bottomRow - 4 * (depthIndex + 1);
    return {boxCaps[(word >> 4) & 15], base / 100.0, top / 100.0, double(topRow) / TileSize, double(bottomRow) / TileSize};
}

int Rampage::Level::stairDirection(int x, int y) const
{
    if (edition == Edition::Demo || !contains(x, y) || wallType(x, y) != ArenaVoxelType::Wall) return 0;
    const int tile = wallTexture(x, y);
    if (tile == stairsDown) return 1;
    if (tile == stairsUp) return -1;
    return 0;
}

bool Rampage::Level::requiresAccessCard() const
{
    return edition == Edition::Retail && number >= 4 && number <= 23; // Retail floor flags at DS:02c1.
}

Rampage::Pickup Rampage::Level::pickupAt(int cell) const
{
    // Retail 0d64 dispatches pickups only from MAP1, including on cells with a FLOR decoration.
    const uint16_t word = walls[cell];
    if ((word >> 8) != 0x80) return Pickup::None;
    const auto it = std::find(itemFlats.begin(), itemFlats.end(), word & 0xFF);
    const auto item = static_cast<Pickup>(it - itemFlats.begin());
    if (isGun(item) || isVtecPart(item) || (item >= Pickup::Shells && item <= Pickup::HighExplosive) ||
        (item >= Pickup::MedPack && item <= Pickup::AccessCard)) return item;
    return Pickup::None;
}

std::optional<Rampage::ActorType> Rampage::Level::enemySpawnAt(int cell) const
{
    const uint16_t word = walls[cell];
    if ((word >> 8) != 0x80) return std::nullopt;
    const auto first = itemFlats.begin() + 12, end = first + Enemies.size();
    const auto it = std::find(first, end, word & 255);
    if (it == end) return std::nullopt;
    return static_cast<ActorType>(it - first);
}

bool Rampage::Level::isDoor(int x, int y) const
{
    return contains(x, y) && wallType(x, y) == ArenaVoxelType::Door;
}

bool Rampage::Level::blocksSight(int x, int y) const
{
    if (!contains(x, y)) return true;
    const int cell = y * width + x;
    uint16_t word = walls[cell];
    int type = word >> 12;
    if (type == 0xB)
    {
        const auto &door = doors.at(cell);
        word = (word & 0xF0FF) | (door.frame() << 9) | ((door.stateType == VoxelDoorAnimationStateType::Closing) << 8);
    }
    // 1cde is also the collision routine for missed shots. FLOR takes precedence over MAP1.
    int flat = (floors[cell] & 0xFF) - 1;
    if (flat < 0)
    {
        // The spawn marker has already become a moving actor. It has no scenery at this cell.
        if (word == 0 || enemySpawnAt(cell)) return false;
        if (type == 0xD) return true;
        if (type == 9) return (word & 0x100) == 0;
        if (type == 8) flat = word & 0xFF;
    }
    if (flat >= 0)
    {
        if (flats.at(flat).solid()) return true;
        type = flat; // 1d10 reuses the flat index in the remaining type checks.
    }
    if (type == 0xB)
    {
        type = word >> 8;
        if ((type & 0xE) == 0) return true;
    }
    if (type & 8) return false;
    if ((word >> 8) == (word & 0xFF)) return true;
    const auto box = platform(word);
    return box.bottom < 0.48 ? box.top > 0.48 : box.bottom < 0.64;
}

bool Rampage::Level::blocksActor(int x, int y, double elevation, bool includeMasks) const
{
    MovementClearance body{0.0, ceilingUnits / 100.0};
    return blocksMovementCell(x, y, elevation, &body) ||
           (includeMasks && movementMaskBlocks(*this, y * width + x, 8, 8));
}

bool Rampage::Level::blocksMovementCell(int x, int y, double elevation, MovementClearance *body) const
{
    if (!contains(x, y))
    {
        return true;
    }
    const int cell = y * width + x;
    const uint16_t word = walls[cell];
    switch (wallType(x, y))
    {
    case ArenaVoxelType::Door:
        if (doors.at(cell).stateType == VoxelDoorAnimationStateType::Closed) return true;
        break;
    case ArenaVoxelType::Raised:
    {
        // fbd5 checks headroom (60 units) and maximum step up (48 units).
        const auto box = platform(word);
        if (box.bottom <= elevation + 0.60)
        {
            if (box.top + 0.60 >= ceilingUnits / 100.0 || box.top > elevation + 0.48) return true;
            if (!body) return false;
            if (!body->settling && box.top > elevation && hasOpenBase(*this, word, box)) return true;
            body->floor = std::max(body->floor, box.top);
        }
        else if (body) body->ceiling = std::min(body->ceiling, box.bottom);
        if (body && body->floor > 0.0 && body->floor + 0.60 >= body->ceiling) return true;
        break;
    }
    case ArenaVoxelType::Edge:
        if (word & 0x100) return true;
        break;
    case ArenaVoxelType::TransparentWall:
        if (!(word & 0x100)) return true;
        break;
    case ArenaVoxelType::Diagonal:
    case ArenaVoxelType::None: break;
    default: return true;
    }
    return false;
}

int Rampage::Level::scenerySprite(int index) const
{
    const auto &flat = flats[index];
    // d271 uses the low byte of the global animation tick, shared by all placed flats.
    return flat.firstSprite + static_cast<uint8_t>(actors.ticks) % flat.frameCount;
}

int Rampage::Level::impactLightRadius(int flat) const
{
    const auto variant = [&](int item, int count) {
        return itemFlats[item] >= 0 && flat >= itemFlats[item] && flat < itemFlats[item] + count;
    };
    if (variant(49, 3)) return 1000;
    if (variant(40, 3) || variant(41, 3) || (itemFlats[18] >= 0 &&
        (flat == itemFlats[18] + 3 || flat == itemFlats[18] + 4))) return 500;
    return 0; // 43d6 passes zero for scenery debris.
}

bool Rampage::Level::destroyScenery(int key)
{
    const auto it = std::find_if(placements.begin(), placements.end(), [&](const Placement &p) { return p.key(width) == key; });
    if (it == placements.end() || flats[it->flat].threshold == 0) return false;
    // 4393 increments the matching map-layer word, selecting the following INF flat.
    auto &word = (it->floorLayer ? floors : walls)[key / 2];
    if ((word & 255) != it->flat) return false;
    ++word;
    it->elevation += flats[it->flat + 1].elevation - flats[it->flat].elevation;
    ++it->flat;
    it->scale = flats[it->flat].scale();
    destroyedScenery.push_back(key);
    ++wallRevision;
    return true;
}

void Rampage::Level::addImpact(int flat, Int2 position, double elevation, bool mirror)
{
    if (contains(position.x >> 7, position.y >> 7) && flat >= 0 && flat < static_cast<int>(flats.size()) &&
        flats[flat].frameCount > 0 && impacts.size() < MaxImpacts)
        impacts.push_back({flat, 0, position, elevation, mirror});
}

Rampage::Level Rampage::loadLevel(Edition edition, std::optional<int> number, const PlayerStats &stats,
                                  const ActorSystem::Defeated &defeated)
{
    Level level;
    level.edition = edition;
    level.actors.stats = stats;
    level.actors.defeated = defeated;
    readMap(level, number);
    readDefinitions(level);
    COLFile palette;
    if (!palette.init("BITENG.COL"))
    {
        throw std::runtime_error("Cannot load BITENG.COL");
    }
    level.palette = palette.getPalette();
    return level;
}
