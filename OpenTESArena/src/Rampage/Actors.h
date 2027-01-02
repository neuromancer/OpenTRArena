#pragma once

#include <array>
#include <bitset>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "GameData.h"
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
        Seeker, Terminator, Infiltrator, MetaBorg, MetaGuard, MetaNode
    };

    // Retail actor records at DS:300c, in INF *ITEM 12..18 order.
    struct EnemyInfo
    {
        const char *name;
        int health, resistance, deathThreshold, score, healthShift;
        int minShot, maxShot, accuracy, burst, regeneration, speed, ammoDrop;
        int shotSound, fallSound, deathSound, alertSound;
    };

    inline constexpr std::array<EnemyInfo, 7> Enemies = {{
        {"Skimmer",     25,  20,    0,   25, 0, 30, 50, 50,  3,  0, 80,  8,  8, -1,  9, 41},
        {"Seeker",      50,  15,    0,   50, 0,  0,  0,  0,  0,  0, 40,  0, -1, -1, 10, 42},
        {"Terminator", 100,  45,  -50,  100, 1, 30, 50, 45,  8, 20, 30,  7,  5, 12, 13, 43},
        {"Infiltrator",100,  40,  -50,  250, 1, 30, 50, 40,  8, 20, 30,  8, 11, 12, 13, 44},
        {"Meta-Borg",  150,  60,  -75,  500, 2, 30, 50, 55, 10, 15, 30, 10, 14, 15, 16, 45},
        {"Meta-Guard", 200,  75, -100, 1000, 2, 40, 60, 65, 12, 10, 35, 11, 17, 18, 19, 46},
        {"Meta-Node", 2000, 145,    0, 5000, 5, 35, 75, 75, 14,  5, 25,  0,  4, 10, 10, 47}
    }};

    struct ActorArt
    {
        EntityAnimationDefinition animation;
        int firstSprite = -1; // Frames are appended in the animation's linearized keyframe order.
        int actionState = -1;
    };

    struct ActorDefinition : ActorArt
    {
        std::unique_ptr<ActorArt> exposed; // The CSM-101's second set of directional and action sprites.
        struct FallFrame { int bottomPadding, visibleHeight; };
        std::array<FallFrame, 4> exposedFallFrames{};
        std::string targetPortrait;
    };

    struct Actor
    {
        ActorType type;
        Int2 position; // Retail coordinates, 128 units per map cell.
        std::optional<Int2> waypoint;
        int health, elevation, heading = 0, cooldown = 0, hoverPhase = 0, hoverPattern = 0;
        bool active = false, seesPlayer = false, announced = false, firing = false;
        enum Pose { Walk, Attack, Reveal, Falling, Down, Rising, Crouch, Dodge };
        Pose pose = Walk;
        int frame = 2, regenTicks = 0, ammoDropCell = -1;
        bool exposed = false, dropped = false;
        EntityAnimationInstance animation;

        const EnemyInfo &info() const { return Enemies[static_cast<size_t>(type)]; }
        int maxHealth() const { return info().health; }
        // Half the widest T-800 walk frame (132 texels) or live CSM-101 frame (122) at 0.75 scale.
        int wallRadius() const
        {
            if (type == ActorType::Terminator) return 50;
            return type == ActorType::Infiltrator ? 46 : 0;
        }
        int lightRadius() const;
    };

    struct ActorView
    {
        int sprite;
        bool mirrored;
        Double2 scale; // Horizontal and vertical map units per texel.
        double elevation;
    };

    struct EncounterEvents
    {
        std::vector<int> sounds; // Slots in the level's @SOUND table.
        int music = -1;          // Contact change. Zero clears combat, 1..4 request a combat cue.
        bool playerHit = false;
    };

    enum class WeaponType { Beretta, Uzi, M16, AK47, Spas, HK95, M30, Vtec };

    struct WeaponInfo
    {
        const char *name, *raiseFile, *muzzleFile;
        int raiseFrames, firingFrames, minDamage, maxDamage, sound;
        bool automatic;
        const char *reloadFile = nullptr;
        int reloadFrames = 0;
    };

    // The retail weapon table at DS:35f1 and the associated CFA frame counts.
    inline constexpr std::array<WeaponInfo, 8> Weapons = {{
        {"Beretta", "UPBERTA.CFA", "MUZBERTA.CFA", 5, 3, 20, 50, 0, false},
        {"Uzi 9mm", "UPUZI.CFA", "MUZUZI.CFA", 5, 2, 30, 60, 1, true},
        {"M-16 Combat Rifle", "UPM16.CFA", "MUZM16.CFA", 7, 3, 25, 75, 2, true},
        {"AK-47 Assault Rifle", "UPAK47.CFA", "MUZAK47.CFA", 5, 3, 50, 100, 3, true},
        {"SPAS-12 Shotgun", "UPSPAS.CFA", "MUZSPAS.CFA", 5, 5, 60, 90, 5, false, "RESPAS.CFA", 5},
        {"HK-95 Mini-Cannon", "UPHK95.CFA", "MUZHK95.CFA", 4, 4, 50, 100, 4, true},
        {"M-30 Grenade Launcher", "UPM30.CFA", "MUZM30.CFA", 6, 6, 100, 200, 6, false, "REM30.CFA", 5},
        {"V-Tec PPC", "UPVTEC.CFA", "MUZVTEC.CFA", 4, 2, 50, 200, 7, true}
    }};

    struct EquippedWeapon
    {
        enum State { Raising, Ready, Firing, Lowering, Reloading };
        WeaponType type, next;
        WeaponAnimationInstance animation;

        explicit EquippedWeapon(WeaponType type = WeaponType::Beretta);
        const WeaponInfo &info() const { return Weapons[static_cast<size_t>(type)]; }
        void lowerTo(WeaponType nextWeapon);
        void update();
    };

    enum class Pickup
    {
        None, Uzi, M16, AK47, Spas, HK95, M30, Shells, Bullets, Scatter, Concussion, HighExplosive,
        MedPack = 19, RepairPack, MedKit, RepairKit, Stimstick, Quickfix, AccessCard,
        FirstVtecPart = 26, LastVtecPart = 39
    };

    constexpr bool isVtecPart(Pickup item) { return item >= Pickup::FirstVtecPart && item <= Pickup::LastVtecPart; }
    constexpr bool isGun(Pickup item) { return item >= Pickup::Uzi && item <= Pickup::M30; }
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
        enum Ammo { Bullets, Shells, Scatter, Concussion, HighExplosive, Charge };
        std::array<int, 6> ammo = {643, 46, 14, 17, 34, 1000};
        int health = 100, grenade = 0, watts = 100;
        std::bitset<Weapons.size()> singleFire; // Manual fire selected for a switchable automatic.
        int score = 0, accessThrough = 0;
        struct Accuracy { unsigned shots = 0, hits = 0; };
        std::array<Accuracy, Weapons.size()> accuracy{};
        std::array<unsigned, Enemies.size()> kills{};
        std::bitset<Weapons.size()> weapons{1}; // Start with the Beretta.
        VtecParts vtecParts;
        struct Cheats { bool enabled = false, fullMap = false, unlimitedAmmo = false, noDamage = false; } cheats;
        int totalArmor() const;
        Ammo ammoType(WeaponType type) const;
        bool automatic(WeaponType type) const;
    };

    struct ActorSystem
    {
        // G.EXE advances actors once per two BIOS timer ticks in the default game loop.
        static constexpr double Tick = 2.0 * 65536.0 / 1193182.0;
        static constexpr int Units = 128;
        std::vector<ActorDefinition> definitions = std::vector<ActorDefinition>(Enemies.size());
        std::vector<Actor> instances;
        static constexpr size_t RetailSpawnLimit = 100, DemoSpawnLimit = 160;
        using Defeated = std::bitset<DemoSpawnLimit>;
        Defeated defeated;
        PlayerStats stats;
        uint64_t ticks = 0;
        bool muzzleFlash = false;
        EquippedWeapon weapon;
        int combatMusic = 0;
        int difficulty = 1, victoryTicks = -1;
        ArenaRandom random{static_cast<uint32_t>(Random().next()) | 1u}; // Retail seeds from the clock, always odd.

        void spawn(ActorType type, int x, int y, Edition edition = Edition::Retail);
        void restoreWallClearance(const Level &level);
        ActorView view(const Actor &actor, Int2 player) const;
        std::optional<PickupNotice> takeItem(Pickup item, int floor);
        int dropAt(int cell) const;
        void selectWeapon(WeaponType type);
        bool occupiesCell(Int2 cell) const;
        struct Target { int actor = -1, scenery = -1; };
        Target aim(const Level &level, const Camera &camera, bool freeLook) const;
        void step(Level &level, const Camera &camera, EncounterEvents &events, bool freeLook, bool triggerHeld);
        void fire(Level &level, const Camera &player, bool freeLook, EncounterEvents &events);

      private:
        std::vector<Int2> waypoints;
        Int2 waypointOrigin{-1, -1};
        uint64_t waypointWallRevision = 0;

        void moveEnemy(Level &level, Actor &actor, Int2 player, int distance, EncounterEvents &events);
        void moveGroundEnemy(Level &level, Actor &actor, Int2 player, int range, EncounterEvents &events);
        std::optional<Int2> chooseWaypoint(const Level &level, const Actor &actor, Int2 player, bool evade);
        void hitPlayer(int power, EncounterEvents &events);
        void hitEnemy(Level &level, Actor &target, bool freeLook, EncounterEvents &events);
        void shoot(const Actor &actor, EncounterEvents &events);
        int difficultyAmount(int amount) const;
        void destroy(Actor &actor, bool contact, EncounterEvents &events);
        bool fireRound(Level &level, const Camera &player, bool freeLook, EncounterEvents &events);
    };
} // namespace Rampage
