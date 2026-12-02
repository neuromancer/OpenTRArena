#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "Actors.h"
#include "../Assets/ArenaTypes.h"
#include "../Utilities/Palette.h"
#include "../Voxels/VoxelDoorAnimationInstance.h"
#include "../Voxels/VoxelFacing.h"

namespace Rampage
{
    constexpr int TileSize = 64;
    using Tile = std::array<uint8_t, TileSize * TileSize>;

    struct Sprite
    {
        int width = 0, height = 0;
        std::vector<uint8_t> pixels;
    };

    struct Placement
    {
        int x, y, sprite;
        double elevation;
        bool floorLayer;
    };

    struct Level;

    struct Door : VoxelDoorAnimationInstance
    {
        static constexpr int LastFrame = 7;
        ArenaDoorType type;
        VoxelFacing2D facing;
        Door(const Level &level, int x, int z);
        int frame() const;
    };

    struct RaisedPlatform
    {
        int cap;
        double bottom, top;
    };

    struct Level
    {
        std::string name, info;
        int number = 0, floorCount = 0, width = 0, height = 0, ceiling = -1;
        int stairsUp = -1, stairsDown = -1;
        int ceilingUnits = 100, boxScale = 256;
        std::array<int, 16> boxSides{}, boxCaps{};
        std::array<int, 64> itemFlats;
        double startX = 0.0, startY = 0.0;
        std::vector<uint16_t> floors, walls;
        uint64_t wallRevision = 0;
        double elapsed = 0.0; // Time accumulated toward the next simulation tick.
        std::vector<Tile> tiles;
        std::unordered_map<int, Door> doors; // Indexed by MAP1 cell.
        std::array<std::string, 256> sounds;
        std::vector<Sprite> sprites;
        std::vector<Placement> placements;
        std::vector<bool> solidFlats;
        ActorSystem actors;
        Palette palette;

        bool contains(int x, int y) const;
        ArenaVoxelType wallType(int x, int y) const;
        int wallTexture(int x, int y) const;
        std::array<Double2, 2> diagonalEndpoints(int x, int y) const;
        bool blocksDiagonalMovement(Int2 position, bool enemy) const;
        bool crossesDiagonal(Double2 start, Double2 end) const;
        RaisedPlatform platform(int x, int y) const;
        int stairDirection(int x, int y) const;
        bool requiresAccessCard() const;
        Pickup pickupAt(int cell) const;
        std::optional<ActorType> enemySpawnAt(int cell) const;
        bool isDoor(int x, int y) const;
        std::optional<int> openDoorAt(int x, int y);
        bool blocksSight(int x, int y) const;
        bool blocksActor(int x, int y, double elevation = 0.0, bool solidDiagonal = true) const;
        void update(const Camera &player, double dt, EncounterEvents &events, bool freeLook = false, bool triggerHeld = false);
    };

    Level loadLevel(std::optional<int> number = std::nullopt, const PlayerStats &stats = {},
                    const ActorSystem::Defeated &defeated = {});
} // namespace Rampage
