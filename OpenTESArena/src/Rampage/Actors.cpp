#include "Actors.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

#include "Scene.h"

namespace
{
    using namespace Rampage;
    constexpr int Live = 0, Explosion = 1, Debris = 2;
    constexpr int Units = ActorSystem::Units;
    constexpr int SightCells = 10; // DS:0332, default retail detail setting.

    Int2 cellOf(Int2 p)
    {
        return {p.x >> 7, p.y >> 7};
    }
    Int2 cellCenter(Int2 p)
    {
        return {p.x * Units + 64, p.y * Units + 64};
    }
    Int2 playerPosition(const Camera &camera)
    {
        return {static_cast<int>(camera.x * Units), static_cast<int>(camera.y * Units)};
    }

    // Retail 3d8b and 3da2 use an integer distance and 512 headings, with zero toward +Y.
    int distance(Int2 a, Int2 b)
    {
        const int x = std::abs(a.x - b.x), y = std::abs(a.y - b.y);
        return std::max(x, y) + (std::min(x, y) >> 2);
    }

    int bearing(Int2 from, Int2 to)
    {
        const Int2 delta = to - from;
        const int x = std::abs(delta.x), y = std::abs(delta.y);
        int angle = x > y ? 127 - (64 * y / x) : 64 * x / std::max(y, 1);
        if (delta.y < 0)
        {
            angle = 255 - angle;
        }
        if (delta.x < 0)
        {
            angle = 511 - angle;
        }
        return angle;
    }

    bool turnToward(Actor &actor, int desired)
    {
        // 270b turns by a quarter of the error; movement/firing waits until aligned.
        int difference = desired - actor.heading;
        if (difference > 256)
        {
            difference -= 511;
        }
        if (difference <= -256)
        {
            difference += 511;
        }
        if (std::abs(difference) <= 8)
        {
            return true;
        }
        actor.heading = (actor.heading + (difference >> 2)) & 511;
        return false;
    }

    // Cell traversal from 1bf3. Check the intervening cell at a diagonal corner too.
    bool clearSight(const Level &level, Int2 from, Int2 to)
    {
        if (!level.contains(from.x, from.y) || !level.contains(to.x, to.y))
        {
            return false;
        }
        if (from.y > to.y)
        {
            std::swap(from, to);
        }
        const int dx = std::abs(to.x - from.x), dy = to.y - from.y;
        const int major = std::max(dx, dy), minor = std::min(dx, dy);
        if (major > SightCells)
        {
            return false;
        }
        const int sx = to.x < from.x ? -1 : 1;
        const Int2 along = dx >= dy ? Int2(sx, 0) : Int2(0, 1);
        const Int2 across = dx >= dy ? Int2(0, 1) : Int2(sx, 0);
        int error = -major;
        for (int i = 0; i <= major; ++i)
        {
            if (level.blocksActor(from.x, from.y))
            {
                return false;
            }
            if (i == major)
            {
                break;
            }
            error += minor;
            if (error >= 0)
            {
                error -= major;
                from = from + across;
                if (level.blocksActor(from.x, from.y))
                {
                    return false;
                }
            }
            from = from + along;
        }
        return true;
    }

    void advance(const Level &level, Actor &actor, int heading, int speed)
    {
        const double angle = heading * (std::numbers::pi / 256.0);
        // The DOS movement routine takes the high signed word of a 16-bit product.
        const auto component = [speed](double direction) {
            return (speed * static_cast<int>(std::lround(32767.0 * direction))) >> 16;
        };
        const Int2 from = actor.position;
        const Int2 next{from.x + component(std::sin(angle)), from.y + component(std::cos(angle))};
        for (const Int2 p : {next, Int2(next.x, from.y), Int2(from.x, next.y)})
        {
            const Int2 cell = cellOf(p);
            if (!level.blocksActor(cell.x, cell.y))
            {
                actor.position = p;
                break;
            }
        }
        if (actor.type == ActorType::Skimmer && (std::abs(actor.position.x - from.x) < std::abs(next.x - from.x) / 2 ||
                                                 std::abs(actor.position.y - from.y) < std::abs(next.y - from.y) / 2))
        {
            actor.position = from;
            actor.waypoint.reset();
        }
    }

    // Signed displacement tables at DS:0dbe and 0dfe, in retail vertical coordinates.
    constexpr int8_t SeekerHover[] = {-1, -1, -2, -2, -3, -3, -2, -2, -1, -1, 0,  0,  0,  0,  1,  1,  2,  2, 3, 3, 2, 2,
                                      1,  1,  0,  0,  0,  0,  0,  0,  0,  0,  -1, -2, -2, -3, -3, -2, -1, 0, 0, 1, 1, 2,
                                      1,  1,  0,  -1, -1, -2, -1, -1, 0,  0,  1,  2,  3,  3,  2,  2,  1,  0, 0, 0};
    constexpr int8_t SkimmerHover[4][16] = {{0, 1, 2, 3, 4, 5, 4, 3, 2, 1, 0, 0, 0, 0, 0, 0},
                                            {0, 0, 0, 1, 2, 3, 3, 2, 1, 0, 0, 0, 0, 0, 0, 0},
                                            {0, 0, 0, 0, 0, 1, 1, 2, 2, 3, 2, 2, 1, 1, 0, 0},
                                            {0, 0, 0, 1, 3, 5, 6, 5, 3, 1, 0, 0, 0, 0, 0, 0}};
} // namespace

Rampage::EquippedWeapon::EquippedWeapon(WeaponType type) : type(type), next(type)
{
    const auto &gun = info();
    for (const int count : {gun.raiseFrames, 1, gun.firingFrames, gun.raiseFrames})
        animation.addState(count * ActorSystem::Tick);
    if (gun.reloadFrames > 0) animation.addState(gun.reloadFrames * ActorSystem::Tick);
    animation.setStateIndex(Raising);
    animation.setNextStateIndex(Ready);
}

void Rampage::EquippedWeapon::lowerTo(WeaponType nextWeapon)
{
    next = nextWeapon;
    animation.setStateIndex(Lowering);
    animation.setNextStateIndex(Raising);
}

void Rampage::EquippedWeapon::update()
{
    animation.update(ActorSystem::Tick);
    if (type != next && animation.currentStateIndex == Raising) *this = EquippedWeapon(next);
    else if (animation.currentStateIndex == Reloading) animation.setNextStateIndex(Ready);
}

void Rampage::ActorSystem::selectWeapon(WeaponType type)
{
    if (weapon.animation.currentStateIndex != EquippedWeapon::Ready || !stats.weapons.test(static_cast<size_t>(type))) return;
    if (type != weapon.type) weapon.lowerTo(type);
    else if (type == WeaponType::M30) stats.grenade = (stats.grenade + 1) % 3;
    else if (type == WeaponType::Vtec) stats.watts = stats.watts % 200 + 50;
}

void Rampage::ActorSystem::spawn(ActorType type, int x, int y)
{
    if (instances.size() >= defeated.size())
    {
        return; // G.EXE 1722, 100 records of 28 bytes.
    }
    const bool skimmer = type == ActorType::Skimmer;
    Actor &actor = instances.emplace_back();
    actor.type = type;
    actor.position = cellCenter({x, y});
    actor.health = actor.maxHealth();
    actor.elevation = skimmer ? 60 : 0;
    const auto &def = definitions[static_cast<int>(type)].animation;
    for (int i = 0; i < def.stateCount; ++i)
    {
        actor.animation.addState(def.states[i].seconds, def.states[i].isLooping);
    }
    actor.animation.setStateIndex(Live);
    if (defeated[instances.size() - 1])
    {
        // On re-entry G.EXE restores the defeated bit at the original spawn position.
        actor.animation.setStateIndex(def.stateCount > Debris ? Debris : Explosion);
        actor.animation.update(actor.animation.targetSeconds);
    }
}

Rampage::ActorView Rampage::ActorSystem::view(const Actor &actor, Int2 player) const
{
    const auto &def = definitions[static_cast<int>(actor.type)];
    const int state = actor.animation.currentStateIndex;
    const auto &list = def.animation.keyframeLists[def.animation.states[state].keyframeListsIndex];
    const int tick = static_cast<int>(std::lround(actor.animation.progressPercent * list.keyframeCount));
    int frame = actor.animation.isLooping ? tick % list.keyframeCount : std::min(tick, list.keyframeCount - 1);
    bool mirrored = false;
    if (state == Live && actor.type == ActorType::Skimmer)
    {
        // 2db9 indexes this signed table by the relative viewing octant.
        constexpr int views[] = {0, -1, -2, -3, 4, 3, 2, 1};
        const int octant = ((actor.heading - bearing(actor.position, player) + 32) & 511) >> 6;
        frame = actor.firing ? 5 : std::abs(views[octant]);
        mirrored = views[octant] < 0;
    }
    const int index = def.animation.getLinearizedKeyframeIndex(state, 0, frame);
    return {def.sprites[index], mirrored};
}

std::optional<Int2> Rampage::ActorSystem::chooseWaypoint(const Level &level, const Actor &actor, Int2 player,
                                                         bool evade)
{
    // 27e2 and 28b9 use the same eight-by-eight visibility grid around the player.
    const Int2 here = cellOf(actor.position);
    std::optional<Int2> best, previous;
    int nearest = 0xFFFF;
    if (!evade && actor.seesPlayer)
    {
        best = cellCenter(cellOf(player));
    }
    for (const Int2 cell : waypoints)
    {
        const int d = distance(here, cell);
        if (!clearSight(level, here, cell))
        {
            continue;
        }
        if (evade ? (d < 2 || (best && random.next(2) == 0)) : (d > nearest))
        {
            continue;
        }
        nearest = d;
        previous = best;
        best = cellCenter(cell);
    }
    if (!evade && previous && random.next(4) != 0)
    {
        return previous;
    }
    return best;
}

int Rampage::PlayerStats::totalArmor() const
{
    return std::accumulate(armor.begin(), armor.end(), 0);
}

Rampage::PlayerStats::Ammo Rampage::PlayerStats::ammoType(WeaponType type) const
{
    switch (type)
    {
    case WeaponType::Spas: return Shells;
    case WeaponType::M30: return static_cast<Ammo>(Scatter + grenade);
    case WeaponType::Vtec: return Charge;
    default: return Bullets;
    }
}

bool Rampage::PlayerStats::automatic(WeaponType type) const
{
    const auto index = static_cast<size_t>(type);
    return Weapons[index].automatic && !singleFire.test(index);
}

std::optional<Rampage::PickupNotice> Rampage::ActorSystem::takeItem(Pickup item, int floor)
{
    // Retail 0d94 dispatches on the INF *ITEM number. Ammo rolls include both endpoints.
    const auto heal = [&](int amount, const char *text) -> std::optional<PickupNotice> {
        if (stats.health >= 100) return std::nullopt;
        stats.health = std::min(100, stats.health + amount);
        stats.score += 50 * (floor - 1);
        return PickupNotice{text, 2};
    };
    const auto repair = [&](int amount, const char *text) -> std::optional<PickupNotice> {
        if (stats.armor == PlayerStats::MaxArmor) return std::nullopt;
        for (size_t i = 0; i < stats.armor.size(); ++i)
        {
            stats.armor[i] = std::min(PlayerStats::MaxArmor[i], stats.armor[i] + amount);
        }
        stats.score += 50 * (floor - 1);
        return PickupNotice{text, 1};
    };
    if (isGun(item))
    {
        const auto index = static_cast<size_t>(item);
        if (stats.weapons.test(index)) return std::nullopt;
        stats.weapons.set(index);
        weapon.lowerTo(static_cast<WeaponType>(index));
        return PickupNotice{};
    }
    switch (item)
    {
    case Pickup::Shells:
        stats.ammo[PlayerStats::Shells] += 1 + random.next(5);
        return PickupNotice{"SPAS SHELLS AQUIRED"};
    case Pickup::Bullets:
        stats.ammo[PlayerStats::Bullets] += 10 + random.next(21);
        return PickupNotice{"AMMO AQUIRED"};
    case Pickup::Scatter:
        stats.ammo[PlayerStats::Scatter] += 1 + random.next(4);
        return PickupNotice{"SCATTER GRENADES AQUIRED"};
    case Pickup::Concussion:
        stats.ammo[PlayerStats::Concussion] += 1 + random.next(2);
        return PickupNotice{"CONCUSSION GRENADES AQUIRED"};
    case Pickup::HighExplosive:
        stats.ammo[PlayerStats::HighExplosive] += 1 + random.next(2);
        return PickupNotice{"HIGH EXPLOSIVE GRENADES AQUIRED"};
    case Pickup::MedPack: return heal(25, "MED PACK AQUIRED");
    case Pickup::MedKit: return heal(10, "MED KIT AQUIRED");
    case Pickup::Stimstick: return heal(5, "STIMSTICK AQUIRED");
    case Pickup::RepairPack: return repair(25, "REPAIR PACK AQUIRED");
    case Pickup::RepairKit: return repair(10, "REPAIR KIT AQUIRED");
    case Pickup::Quickfix: return repair(5, "QUICKFIX AQUIRED");
    case Pickup::AccessCard:
        stats.accessThrough = std::max(stats.accessThrough, floor);
        stats.score += 100 * (floor - 1);
        return PickupNotice{"ACCESS CARD", 4};
    default:
        if (!isVtecPart(item)) return std::nullopt;
        const auto part = static_cast<int>(item) - static_cast<int>(Pickup::FirstVtecPart);
        if (stats.vtecParts.test(part)) return PickupNotice{};
        stats.vtecParts.set(part);
        if (stats.vtecParts.all())
        {
            stats.weapons.set(static_cast<size_t>(WeaponType::Vtec));
            if (weapon.type == WeaponType::Vtec) weapon = EquippedWeapon(WeaponType::Vtec);
            else weapon.lowerTo(WeaponType::Vtec);
        }
        return PickupNotice{};
    }
}

bool Rampage::ActorSystem::occupiesCell(Int2 cell) const
{
    return std::any_of(instances.begin(), instances.end(), [&](const Actor &actor) {
        return actor.active && actor.animation.currentStateIndex == Live && cellOf(actor.position) == cell;
    });
}

void Rampage::ActorSystem::hitPlayer(int power)
{
    if (stats.cheats.noDamage) return; // Retail 405b exits before choosing an armor location.
    // 405b first applies the hit location's protection and armor, then carries excess damage to health.
    constexpr int lastRoll[] = {1, 4, 7, 19, 21, 23, 25, 27, 29, 31};
    constexpr int protection[] = {30, 20, 20, 45, 15, 15, 15, 15, 20, 20};
    const int roll = random.next(32);
    const int part = static_cast<int>(std::lower_bound(std::begin(lastRoll), std::end(lastRoll), roll) - lastRoll);
    const int damage = std::max(0, power - protection[part]);
    stats.health = std::max(0, stats.health - std::max(0, damage - stats.armor[part]));
    stats.armor[part] = std::max(0, stats.armor[part] - damage);
}

void Rampage::ActorSystem::destroy(Actor &actor, bool contact, EncounterEvents &events)
{
    const bool seeker = actor.type == ActorType::Seeker;
    defeated.set(&actor - instances.data());
    actor.animation.setStateIndex(Explosion);
    actor.waypoint.reset();
    actor.seesPlayer = false;
    actor.elevation = seeker ? actor.elevation - (contact ? 30 : 37) : 5;
    events.sounds.push_back(seeker ? 10 : 9);
    if (contact)
    {
        hitPlayer(50);
    }
    else
    {
        stats.score += seeker ? 50 : 25; // Retail 191c awards kills made by the player.
    }
}

void Rampage::ActorSystem::moveEnemy(const Level &level, Actor &actor, Int2 player, int range, EncounterEvents &events)
{
    const bool seeker = actor.type == ActorType::Seeker;
    actor.firing = false;
    if (seeker)
    {
        actor.elevation -= SeekerHover[actor.hoverPhase];
        actor.hoverPhase = (actor.hoverPhase + 1) % std::size(SeekerHover);
        if (range < Units)
        {
            destroy(actor, true, events);
            return;
        }
        actor.animation.update(Tick);
        if (actor.seesPlayer)
        {
            actor.waypoint.reset();
            actor.heading = bearing(actor.position, player);
            advance(level, actor, actor.heading, 40);
            return;
        }
    }
    else if (actor.hoverPhase > 0)
    {
        const int delta = SkimmerHover[actor.hoverPattern % 4][actor.hoverPhase - 1];
        actor.elevation += actor.hoverPattern < 4 ? delta : -delta;
        actor.hoverPhase = (actor.hoverPhase + 1) % 17;
    }
    if (!seeker && actor.hoverPhase == 0 && actor.seesPlayer && actor.cooldown > 0)
    {
        --actor.cooldown;
    }

    if (actor.waypoint && distance(actor.position, *actor.waypoint) <= 30)
    {
        actor.position = *actor.waypoint;
        actor.waypoint.reset();
    }
    if (!actor.waypoint && !seeker && actor.seesPlayer && range <= 8 * Units)
    {
        if (actor.cooldown > 0 || !turnToward(actor, bearing(actor.position, player)))
        {
            return;
        }
        actor.firing = true;
        events.sounds.push_back(8);
        // 2ddc rolls 0..100 inclusive against the Skimmer's hit chance of 50.
        if (random.next(101) <= 50)
        {
            hitPlayer(30 + random.next(20));
        }
        const int roll = random.next();
        if (static_cast<int16_t>(roll) > 32000)
        {
            return;
        }
        actor.cooldown = 3 + (roll & 3);
        actor.waypoint = chooseWaypoint(level, actor, player, true);
        actor.hoverPattern = actor.elevation > 75 ? 4 + random.next(4) : random.next(actor.elevation <= 30 ? 4 : 8);
        actor.hoverPhase = 1;
        return;
    }
    if (!actor.waypoint)
    {
        actor.waypoint = chooseWaypoint(level, actor, player, false);
        if (!actor.waypoint)
        {
            return;
        }
        actor.heading = bearing(actor.position, *actor.waypoint);
    }
    const int desired = bearing(actor.position, *actor.waypoint);
    if (seeker || turnToward(actor, desired))
    {
        advance(level, actor, seeker ? desired : actor.heading, seeker ? 40 : 80);
    }
}

void Rampage::ActorSystem::step(const Level &level, const Camera &camera, EncounterEvents &events,
                              bool freeLook, bool triggerHeld)
{
    const Int2 player = playerPosition(camera);
    const Int2 cell = cellOf(player);
    if (cell != waypointOrigin || waypointWallRevision != level.wallRevision)
    {
        waypoints.clear();
        for (int y = cell.y - 8; y < cell.y + 8; y += 2)
        {
            for (int x = cell.x - 8; x < cell.x + 8; x += 2)
            {
                if (clearSight(level, {x, y}, cell))
                {
                    waypoints.push_back({x, y});
                }
            }
        }
        waypointOrigin = cell;
        waypointWallRevision = level.wallRevision;
    }

    bool contact = false;
    for (Actor &actor : instances)
    {
        const int range = distance(actor.position, player);
        if (actor.animation.currentStateIndex == Explosion)
        {
            actor.animation.update(Tick);
            if (actor.animation.isFinished())
            {
                if (actor.animation.stateCount > Debris)
                {
                    actor.animation.setStateIndex(Debris);
                }
                else
                {
                    actor.active = false;
                }
            }
            continue;
        }
        if (actor.animation.currentStateIndex == Debris)
        {
            actor.active = range <= 15 * Units;
            actor.elevation = -18;
            continue;
        }
        actor.seesPlayer = range <= SightCells * Units && clearSight(level, cell, cellOf(actor.position));
        if (actor.seesPlayer)
        {
            contact = true;
            if (!actor.announced)
            {
                events.sounds.push_back(actor.type == ActorType::Skimmer ? 41 : 42);
                actor.announced = true;
            }
        }
        if (range > 15 * Units)
        {
            actor.active = false;
            actor.announced = false;
        }
        else if (!actor.active)
        {
            actor.active = true;
            actor.waypoint.reset();
        }
        else
        {
            moveEnemy(level, actor, player, range, events);
        }
    }
    if (contact != (combatMusic != 0))
    {
        combatMusic = contact ? 1 + random.next(4) : 0;
        events.music = combatMusic;
    }
    ++ticks;
    stats.ammo[PlayerStats::Charge] = std::min(1000, stats.ammo[PlayerStats::Charge] + 11);
    if (stats.health > 0)
    {
        const int state = weapon.animation.currentStateIndex;
        const double seconds = weapon.animation.currentSeconds;
        // 2ef0 fires each remaining muzzle frame of an Uzi or HK-95 burst after release.
        if (state == EquippedWeapon::Firing && seconds >= Tick && (weapon.type == WeaponType::Uzi || weapon.type == WeaponType::HK95))
            fireRound(level, camera, freeLook, events);
        else if (triggerHeld && stats.automatic(weapon.type)) fire(level, camera, freeLook, events);
        if (state == EquippedWeapon::Reloading)
        {
            if (weapon.type == WeaponType::Spas && seconds == 0) events.sounds.push_back(25);
            if (weapon.type == WeaponType::M30 && seconds == Tick) events.sounds.push_back(26);
        }
    }
    weapon.update();
}

int Rampage::ActorSystem::aimedActor(const Level &level, const Camera &camera, bool freeLook) const
{
    const Int2 player = playerPosition(camera);
    const Double2 forward(std::cos(camera.angle), std::sin(camera.angle));
    double nearest = SightCells * Units;
    int target = -1;
    for (int i = 0; i < static_cast<int>(instances.size()); ++i)
    {
        const Actor &actor = instances[i];
        if (!actor.active || actor.animation.currentStateIndex != Live ||
            distance(actor.position, player) > SightCells * Units ||
            !clearSight(level, cellOf(player), cellOf(actor.position)))
        {
            continue;
        }
        const Int2 diff = actor.position - player;
        const double depth = diff.x * forward.x + diff.y * forward.y;
        if (depth <= 0.0 || depth >= nearest)
        {
            continue;
        }
        const auto facing = view(actor, player);
        const Sprite &sprite = level.sprites[facing.sprite];
        const int column = static_cast<int>(std::floor(sprite.width * 0.5 + diff.x * forward.y - diff.y * forward.x));
        if (column < 0 || column >= sprite.width)
        {
            continue;
        }
        const int u = facing.mirrored ? sprite.width - column - 1 : column;
        // Classic targeting checks the center column. Free look also tests the aimed elevation.
        const double eye = (camera.elevation + 0.5) * Units;
        const int v = static_cast<int>(std::floor(sprite.height + actor.elevation -
                                                  (eye + depth * std::tan(camera.pitch))));
        const int first = freeLook ? v : 0, end = freeLook ? v + 1 : sprite.height;
        for (int y = std::max(0, first); y < std::min(sprite.height, end); ++y)
        {
            if (sprite.pixels[y * sprite.width + u] != 0)
            {
                nearest = depth;
                target = i;
                break;
            }
        }
    }
    return target;
}

void Rampage::ActorSystem::fire(const Level &level, const Camera &camera, bool freeLook, EncounterEvents &events)
{
    if (weapon.animation.currentStateIndex != EquippedWeapon::Ready || stats.health == 0) return;
    if (!fireRound(level, camera, freeLook, events)) return;
    weapon.animation.setStateIndex(EquippedWeapon::Firing);
    weapon.animation.setNextStateIndex(weapon.info().reloadFrames > 0 ? EquippedWeapon::Reloading : EquippedWeapon::Ready);
}

bool Rampage::ActorSystem::fireRound(const Level &level, const Camera &camera, bool freeLook, EncounterEvents &events)
{
    const bool ppc = weapon.type == WeaponType::Vtec;
    int &ammo = stats.ammo[stats.ammoType(weapon.type)];
    const int cost = ppc ? stats.watts : 1;
    // Retail 4283 checks the supply before applying the unlimited-ammo flag.
    if (ammo < cost)
    {
        if (!ppc) events.sounds.push_back(39);
        return false;
    }
    if (!stats.cheats.unlimitedAmmo) ammo -= cost;
    const auto &gun = weapon.info();
    events.sounds.push_back(ppc && stats.watts <= 100 ? 40 : gun.sound);
    const int index = aimedActor(level, camera, freeLook);
    if (index >= 0)
    {
        Actor &target = instances[index];
        // Retail damage routine 2aa3. Zero HP is still alive.
        const int resistance = target.type == ActorType::Skimmer ? 20 : 15;
        int low = gun.minDamage, high = gun.maxDamage;
        if (weapon.type == WeaponType::M30)
        {
            constexpr int minima[] = {50, 75, 100}, maxima[] = {100, 150, 200};
            low = minima[stats.grenade];
            high = maxima[stats.grenade];
        }
        const int damage = ppc ? stats.watts : low + random.next(high - low + 1);
        target.health -= std::max(0, damage - resistance);
        target.waypoint.reset();
        if (target.health < 0)
        {
            destroy(target, false, events);
        }
    }
    if (weapon.type == WeaponType::M30) events.sounds.push_back(9);
    return true;
}
