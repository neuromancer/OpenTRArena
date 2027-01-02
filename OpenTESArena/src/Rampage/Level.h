#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "Actors.h"
#include "GameData.h"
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

    struct FlatDefinition
    {
        int firstSprite = -1, frameCount = 0;
        int flags = 0, threshold = 0, debris = 0, sound = 0; // Retail defaults an omitted S to sound slot zero.
        double elevation = 0.0;
        bool solid() const { return (flags & 1) != 0; }
        bool enlarged() const { return (flags & 4) != 0; }
        double scale() const { return enlarged() ? 4.0 : 1.0; } // G.EXE 0xc81a.
    };

    struct Placement
    {
        int x, y, flat;
        double elevation;
        bool floorLayer;
        double scale = 1.0; // Map units per sprite texel, shared by rendering and aiming.
        int key(int width) const { return 2 * (y * width + x) + floorLayer; }
    };

    struct Impact
    {
        int flat, frame;
        Int2 position;
        double elevation;
        bool mirrored;
    };

    struct LevelLight
    {
        Int2 position;
        int radius; // Horizontal retail units (128 per map cell).
        bool operator==(const LevelLight &) const = default;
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
        double vTop, vBottom; // Vertical texture coordinates on the side faces.
    };

    struct MovementClearance
    {
        double floor, ceiling; // Shared by all cells under a walking body's footprint.
        bool settling = false; // An existing position can already overlap a tabletop in an older save.
    };

    struct Level
    {
        Edition edition = Edition::Retail;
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
        std::vector<LevelLight> lights;
        std::vector<FlatDefinition> flats;
        std::vector<int> destroyedScenery; // Cell and layer keys, independent of the order of the placements.
        static constexpr size_t MaxImpacts = 30; // Retail effect pool at DS:21bc.
        std::vector<Impact> impacts;
        ActorSystem actors;
        Palette palette;

        bool contains(int x, int y) const;
        ArenaVoxelType wallType(int x, int y) const;
        int wallTexture(int x, int y) const;
        static std::array<Double2, 2> edgeEndpoints(int x, int y, int direction);
        std::array<Double2, 2> diagonalEndpoints(int x, int y) const;
        bool blocksMovementMask(Int2 position, bool enemy) const;
        bool crossesDiagonal(Double2 start, Double2 end) const;
        RaisedPlatform platform(uint16_t word) const;
        RaisedPlatform platform(int x, int y) const { return platform(walls[y * width + x]); }
        int stairDirection(int x, int y) const;
        bool requiresAccessCard() const;
        Pickup pickupAt(int cell) const;
        std::optional<ActorType> enemySpawnAt(int cell) const;
        bool isDoor(int x, int y) const;
        std::optional<int> openDoorAt(int x, int y);
        bool blocksSight(int x, int y) const;
        bool blocksActor(int x, int y, double elevation = 0.0, bool includeMasks = true) const;
        // A walking body accumulates support and headroom. Point probes use the retail cell test.
        bool blocksMovementCell(int x, int y, double elevation, MovementClearance *body) const;
        int scenerySprite(int flat) const;
        int impactLightRadius(int flat) const;
        bool destroyScenery(int key);
        void addImpact(int flat, Int2 position, double elevation, bool mirror = false);
        void update(const Camera &player, double dt, EncounterEvents &events, bool freeLook = false, bool triggerHeld = false);
    };

    Level loadLevel(Edition edition, std::optional<int> number = std::nullopt, const PlayerStats &stats = {},
                    const ActorSystem::Defeated &defeated = {});
} // namespace Rampage
