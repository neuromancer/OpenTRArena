#pragma once

#include <array>
#include <optional>
#include <vector>

#include "../Entities/EntityAnimationInstance.h"
#include "../Math/Random.h"
#include "../Math/Vector2.h"
#include "../Player/WeaponAnimation.h"

namespace Rampage
{
    struct Camera;
    struct Level;

    enum class ActorType
    {
        Skimmer,
        Seeker
    };

    struct ActorDefinition
    {
        EntityAnimationDefinition animation;
        std::vector<int> sprites; // Indexed by the animation's linearized keyframe.
        std::string targetPortrait;
    };

    struct Actor
    {
        ActorType type;
        Int2 position; // Retail coordinates, 128 units per map cell.
        std::optional<Int2> waypoint;
        int health, elevation, heading = 0, cooldown = 0, hoverPhase = 0, hoverPattern = 0;
        bool active = false, seesPlayer = false, announced = false, firing = false;
        EntityAnimationInstance animation;

        int maxHealth() const { return type == ActorType::Skimmer ? 25 : 50; }
    };

    struct ActorView
    {
        int sprite;
        bool mirrored;
    };

    struct EncounterEvents
    {
        std::vector<int> sounds; // Slots in the level's @SOUND table.
        int music = -1;          // Zero resumes exploration, 1..4 select a combat cue.
    };

    struct ActorSystem
    {
        enum WeaponState { Raising, Ready, Firing };
        static constexpr std::array<int, 3> BerettaFrameCounts = {5, 1, 3};
        // G.EXE advances actors once per two BIOS timer ticks in the default game loop.
        static constexpr double Tick = 2.0 * 65536.0 / 1193182.0;
        static constexpr int Units = 128;
        std::array<ActorDefinition, 2> definitions;
        std::vector<Actor> instances;
        // Initial ammunition from the retail player record at DS:2956.
        int playerHealth = 100, ammunition = 643, shells = 46, scatter = 14, concussion = 17, highExplosive = 34;
        int score = 0;
        uint64_t ticks = 0;
        WeaponAnimationInstance weaponAnimation;

        ActorSystem();
        void spawn(ActorType type, int x, int y);
        ActorView view(const Actor &actor, Int2 player) const;
        int totalArmor() const;
        int aimedActor(const Level &level, const Camera &camera, bool freeLook) const;
        void update(const Level &level, const Camera &player, double dt, EncounterEvents &events);
        void fire(const Level &level, const Camera &player, bool freeLook, EncounterEvents &events);

      private:
        ArenaRandom random{static_cast<uint32_t>(Random().next()) |
                           1u}; // Retail 70a4 seeds from the clock, always odd.
        std::array<int, 10> armor = {60, 85, 85, 120, 60, 60, 75, 75, 90, 90};
        std::vector<Int2> waypoints;
        Int2 waypointOrigin{-1, -1};
        uint64_t waypointWallRevision = 0;
        double elapsed = 0.0;
        bool inCombat = false;

        void step(const Level &level, Int2 player, EncounterEvents &events);
        void moveEnemy(const Level &level, Actor &actor, Int2 player, int distance, EncounterEvents &events);
        std::optional<Int2> chooseWaypoint(const Level &level, const Actor &actor, Int2 player, bool evade);
        void hitPlayer(int power);
        void destroy(Actor &actor, bool contact, EncounterEvents &events);
    };
} // namespace Rampage
