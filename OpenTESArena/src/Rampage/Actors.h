#pragma once

#include <array>
#include <bitset>
#include <optional>
#include <string>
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

    enum class WeaponType { Beretta, Uzi };

    struct WeaponInfo
    {
        const char *name, *raiseFile, *muzzleFile;
        int raiseFrames, firingFrames, minDamage, maxDamage, sound;
        bool automatic;
    };

    // The retail weapon table at DS:35f1 and the associated CFA frame counts.
    inline constexpr std::array<WeaponInfo, 2> Weapons = {{
        {"Beretta", "UPBERTA.CFA", "MUZBERTA.CFA", 5, 3, 20, 50, 0, false},
        {"Uzi 9mm", "UPUZI.CFA", "MUZUZI.CFA", 5, 2, 30, 60, 1, true}
    }};

    struct EquippedWeapon
    {
        enum State { Raising, Ready, Firing, Lowering };
        WeaponType type, next;
        WeaponAnimationInstance animation;

        explicit EquippedWeapon(WeaponType type = WeaponType::Beretta);
        const WeaponInfo &info() const { return Weapons[static_cast<size_t>(type)]; }
        void lowerTo(WeaponType nextWeapon);
        void update();
    };

    enum class Pickup
    {
        None, Uzi, Shells = 7, Bullets, Scatter, Concussion, HighExplosive,
        MedPack = 19, RepairPack, MedKit, RepairKit, Stimstick, Quickfix, AccessCard,
        FirstVtecPart = 26, LastVtecPart = 39
    };

    constexpr bool isVtecPart(Pickup item) { return item >= Pickup::FirstVtecPart && item <= Pickup::LastVtecPart; }
    constexpr int VtecPartCount = static_cast<int>(Pickup::LastVtecPart) - static_cast<int>(Pickup::FirstVtecPart) + 1;
    using VtecParts = std::bitset<VtecPartCount>;

    struct PickupNotice
    {
        std::string text;
        int color = 14;
        bool operator==(const PickupNotice &) const = default;
    };

    struct PlayerStats
    {
        // Initial values from the retail player record at DS:2956.
        static constexpr std::array<int, 10> MaxArmor = {60, 85, 85, 120, 60, 60, 75, 75, 90, 90};
        std::array<int, 10> armor = MaxArmor;
        int health = 100, ammunition = 643, shells = 46, scatter = 14, concussion = 17, highExplosive = 34;
        int score = 0, accessThrough = 0;
        std::bitset<Weapons.size()> weapons{1}; // Start with the Beretta.
        VtecParts vtecParts;
        int totalArmor() const;
    };

    struct ActorSystem
    {
        // G.EXE advances actors once per two BIOS timer ticks in the default game loop.
        static constexpr double Tick = 2.0 * 65536.0 / 1193182.0;
        static constexpr int Units = 128;
        std::array<ActorDefinition, 2> definitions;
        std::vector<Actor> instances;
        using Defeated = std::bitset<100>; // Retail saves one bit per spawn on each floor.
        Defeated defeated;
        PlayerStats stats;
        uint64_t ticks = 0;
        EquippedWeapon weapon;
        int combatMusic = 0;
        ArenaRandom random{static_cast<uint32_t>(Random().next()) | 1u}; // Retail seeds from the clock, always odd.

        void spawn(ActorType type, int x, int y);
        ActorView view(const Actor &actor, Int2 player) const;
        std::optional<PickupNotice> takeItem(Pickup item, int floor);
        void selectWeapon(WeaponType type);
        bool occupiesCell(Int2 cell) const;
        int aimedActor(const Level &level, const Camera &camera, bool freeLook) const;
        void step(const Level &level, const Camera &camera, EncounterEvents &events, bool freeLook, bool triggerHeld);
        void fire(const Level &level, const Camera &player, bool freeLook, EncounterEvents &events);

      private:
        std::vector<Int2> waypoints;
        Int2 waypointOrigin{-1, -1};
        uint64_t waypointWallRevision = 0;

        void moveEnemy(const Level &level, Actor &actor, Int2 player, int distance, EncounterEvents &events);
        std::optional<Int2> chooseWaypoint(const Level &level, const Actor &actor, Int2 player, bool evade);
        void hitPlayer(int power);
        void destroy(Actor &actor, bool contact, EncounterEvents &events);
        bool fireRound(const Level &level, const Camera &player, bool freeLook, EncounterEvents &events);
    };
} // namespace Rampage
