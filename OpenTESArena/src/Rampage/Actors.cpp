#include "Actors.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

#include "Scene.h"
#include "../Math/ArenaMathUtils.h"
#include "../Math/MathUtils.h"
#include "../Voxels/VoxelUtils.h"

namespace
{
    using namespace Rampage;
    constexpr int Live = 0, Explosion = 1, Debris = 2;
    constexpr int Units = ActorSystem::Units;
    constexpr int SightCells = 10; // DS:0332, default retail detail setting.
    constexpr int ActiveRange = 15 * Units;
    constexpr int FirstShotStep = 64, ShotStep = 254; // Speeds used by retail 4422.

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

    bool touchesCell(Int2 p, int radius, Int2 cell)
    {
        if (radius == 0) return cellOf(p) == cell;
        const int x = cell.x * Units, y = cell.y * Units;
        const int dx = p.x - std::clamp(p.x, x, x + Units), dy = p.y - std::clamp(p.y, y, y + Units);
        return dx * dx + dy * dy < radius * radius;
    }

    struct EnemyPlacement
    {
        std::optional<Int2> blocker;
        int floorHeight = 0;
    };

    std::optional<std::array<Double2, 2>> blockingEdge(const Level &level, Int2 cell)
    {
        const auto type = level.wallType(cell.x, cell.y);
        if (type == ArenaVoxelType::Diagonal) return level.diagonalEndpoints(cell.x, cell.y);
        const uint16_t word = level.walls[cell.y * level.width + cell.x];
        if (type == ArenaVoxelType::Edge && (word & 0x100)) return level.edgeEndpoints(cell.x, cell.y, (word >> 6) & 3);
        return std::nullopt;
    }

    EnemyPlacement checkEnemyPlacement(const Level &level, const Actor &actor, Int2 p, bool settling = false)
    {
        const int radius = actor.wallRadius();
        const Int2 center = cellOf(p);
        if (radius == 0)
        {
            if (level.blocksMovementCell(center.x, center.y, 0.0, nullptr) || level.blocksMovementMask(p, true)) return {center};
            return {};
        }
        const double feet = actor.elevation / double(Units);
        MovementClearance body{0.0, level.ceilingUnits / 100.0, settling};
        const Int2 near = cellOf(p - Int2(radius, radius)), far = cellOf(p + Int2(radius, radius));
        for (int y = near.y; y <= far.y; ++y)
            for (int x = near.x; x <= far.x; ++x)
            {
                if (!touchesCell(p, radius, {x, y})) continue;
                if (!level.contains(x, y)) return {Int2(x, y)};
                if (const auto barrier = blockingEdge(level, {x, y}))
                {
                    const auto &[a, b] = *barrier;
                    const Double2 point(p.x, p.y), start = a * Units, edge = (b - a) * Units;
                    const double t = std::clamp((point - start).dot(edge) / edge.lengthSquared(), 0.0, 1.0);
                    if ((point - (start + edge * t)).lengthSquared() < radius * radius) return {Int2(x, y)};
                    continue;
                }
                if (level.blocksMovementCell(x, y, feet, &body)) return {Int2(x, y)};
            }
        if (level.blocksMovementMask(p, true)) return {center};
        return {std::nullopt, MathUtils::ceilToInt(body.floor * Units)};
    }

    // Retail 3da2 uses 512 headings, with zero toward +Y.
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
        if (from == to) return true;
        if (from.y >= to.y)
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
        // 1d67 skips the starting cell for flats and diagonals, in the traversal's sorted order.
        const int startType = level.walls[from.y * level.width + from.x] >> 12;
        const bool skipStart = startType == 8 || startType == 0xD;
        int error = -major;
        for (int i = 0; i <= major; ++i)
        {
            if ((i != 0 || !skipStart) && level.blocksSight(from.x, from.y))
            {
                return false;
            }
            error += minor;
            if (error >= 0)
            {
                error -= major;
                from = from + across;
                if (level.blocksSight(from.x, from.y))
                {
                    return false;
                }
            }
            from = from + along;
        }
        return true;
    }

    // Return the horizontal distance to the first surface along the sightline.
    std::optional<double> mapHitDepth(const Level &level, const Camera &camera, Double2 forward,
                                      double depth, double slope, bool freeLook, bool *blocksWholeColumn = nullptr)
    {
        if (blocksWholeColumn) *blocksWholeColumn = false;
        const Double2 start(camera.x, camera.y);
        const double ceiling = level.ceilingUnits / 100.0;
        const double eye = camera.elevation + 0.5;
        std::optional<double> nearest;
        const auto record = [&](double t) {
            if (t >= 0.0 && t <= depth && (!nearest || t < *nearest)) nearest = t;
        };
        if (slope != 0.0) record(((slope > 0.0 ? ceiling : 0.0) - eye) / slope);

        const auto face = [&](const std::array<Double2, 2> &edge, double bottom, double top, int cutoutTile = -1,
                              double vTop = 0.0, double vBottom = 1.0) {
            const auto &[a, b] = edge;
            const Double2 side = b - a;
            const double divisor = forward.cross(side);
            if (MathUtils::almostZero(divisor)) return;
            const double t = (a - start).cross(side) / divisor;
            const double u = (a - start).cross(forward) / divisor;
            const double height = eye + t * slope;
            if (t < 0.0 || t > depth || u < 0.0 || u > 1.0 || height < bottom || height > std::min(top, ceiling)) return;
            if (cutoutTile >= 0)
            {
                const auto texel = [](double uv) {
                    return std::min(static_cast<int>((uv - std::floor(uv)) * TileSize), TileSize - 1);
                };
                const double v = std::lerp(vTop, vBottom, (top - height) / (top - bottom));
                if (level.tiles[cutoutTile][texel(v) * TileSize + texel(u)] == 0) return;
            }
            else if (blocksWholeColumn && t < depth && bottom <= 0.0 && top >= ceiling)
                *blocksWholeColumn = true;
            record(t);
        };
        const Double2 end = start + forward * nearest.value_or(depth);
        const int minX = std::max(0, MathUtils::ceilToInt(std::min(start.x, end.x)) - 1);
        const int minY = std::max(0, MathUtils::ceilToInt(std::min(start.y, end.y)) - 1);
        const int maxX = std::min(level.width - 1, MathUtils::floorToInt(std::max(start.x, end.x)));
        const int maxY = std::min(level.height - 1, MathUtils::floorToInt(std::max(start.y, end.y)));
        for (int y = minY; y <= maxY; ++y)
            for (int x = minX; x <= maxX; ++x)
            {
                const auto type = level.wallType(x, y);
                if (type == ArenaVoxelType::Diagonal)
                {
                    face(level.diagonalEndpoints(x, y), 0.0, ceiling);
                    continue;
                }
                if (type == ArenaVoxelType::Edge || type == ArenaVoxelType::TransparentWall)
                {
                    const int tile = level.wallTexture(x, y);
                    if (tile < 0) continue;
                    const uint16_t word = level.walls[y * level.width + x];
                    if (type == ArenaVoxelType::Edge)
                    {
                        const double bottom = ((word >> 9) & 7) * 0.08;
                        face(level.edgeEndpoints(x, y, (word >> 6) & 3), bottom, bottom + ceiling, tile);
                    }
                    else
                        for (int i = 0; i < 4; ++i) face(level.edgeEndpoints(x, y, i), 0.0, ceiling, tile);
                    continue;
                }
                if (type == ArenaVoxelType::Door)
                {
                    if (!level.blocksSight(x, y)) continue;
                    if (freeLook)
                    {
                        const auto normal = VoxelUtils::getNormal(level.doors.at(y * level.width + x).facing);
                        const Double2 center(x + 0.5, y + 0.5), halfEdge(-normal.z * 0.5, normal.x * 0.5);
                        face({center - halfEdge, center + halfEdge}, 0.0, ceiling);
                        continue;
                    }
                }
                else if (type == ArenaVoxelType::Raised)
                {
                    const auto box = level.platform(x, y);
                    const double top = std::min(box.top, ceiling);
                    if (top <= box.bottom) continue;
                    if (slope != 0.0)
                    {
                        for (double cap : {box.bottom, top})
                        {
                            const double t = (cap - eye) / slope;
                            const Double2 point = start + forward * t;
                            if (point.x >= x && point.x <= x + 1 && point.y >= y && point.y <= y + 1) record(t);
                        }
                    }
                    // Raised sides use a slice of the tile. The caps above are opaque, including on tables.
                    const int tile = level.wallTexture(x, y);
                    for (int i = 0; i < 4; ++i)
                        face(level.edgeEndpoints(x, y, i), box.bottom, box.top, tile, box.vTop, box.vBottom);
                    continue;
                }
                else if (type != ArenaVoxelType::Wall) continue;
                for (int i = 0; i < 4; ++i) face(level.edgeEndpoints(x, y, i), 0.0, ceiling);
            }
        return nearest;
    }

    struct SceneryHit
    {
        int placement, column;
        double depth; // Retail units along the viewing direction.
    };

    SceneryHit firstScenery(const Level &level, const Camera &camera, Double2 eyeXZ, Double2 forward,
                            double slope, bool freeLook, double maxDepth)
    {
        const Double2 right = forward.rightPerp();
        const double eye = (camera.elevation + 0.5) * Units;
        SceneryHit hit{-1, 0, maxDepth};
        for (int i = 0; i < static_cast<int>(level.placements.size()); ++i)
        {
            const auto &p = level.placements[i];
            const auto &flat = level.flats[p.flat];
            if ((!flat.solid() && flat.threshold == 0) || (!p.floorLayer && level.walls[p.y * level.width + p.x] == 0)) continue;
            const Int2 center = cellCenter({p.x, p.y});
            const Double2 diff = Double2(center.x, center.y) - eyeXZ;
            const double depth = diff.dot(forward);
            if (depth <= 0 || depth >= hit.depth) continue;
            const Sprite &sprite = level.sprites[level.scenerySprite(p.flat)];
            const double scale = flat.scale();
            const int u = MathUtils::floorToInt(sprite.width * 0.5 - diff.dot(right) / scale);
            if (u < 0 || u >= sprite.width) continue;
            const double bottom = std::max(0.0, p.elevation);
            const double top = std::min(p.elevation + sprite.height * scale / Units, level.ceilingUnits / 100.0);
            if (top <= bottom) continue;
            double height = (bottom + top) * 0.5;
            if (freeLook)
            {
                height = (eye + depth * slope) / Units;
                const int v = MathUtils::floorToInt(sprite.height - (height - p.elevation) * Units / scale);
                if (v < 0 || v >= sprite.height || !sprite.pixels[v * sprite.width + u]) continue;
            }
            if (height < 0.0 || height > level.ceilingUnits / 100.0) continue;
            if (!freeLook)
            {
                // Classic picks a projected column, so each sprite has its own sightline.
                const double mapDepth = depth / Units;
                const auto obstruction = mapHitDepth(level, camera, forward, mapDepth, (height - eye / Units) / mapDepth, false);
                if (obstruction && *obstruction < mapDepth) continue;
            }
            hit = {i, u, depth};
        }
        return hit;
    }

    bool infiltratorSeesPlayer(const Level &level, const Camera &camera, const Actor &actor)
    {
        const Double2 eyeXZ = Double2(camera.x, camera.y) * Units;
        const Double2 diff = Double2(actor.position.x, actor.position.y) - eyeXZ;
        const double distance = diff.length();
        if (distance == 0.0) return true;
        const Double2 direction = diff / distance;
        const double depth = distance / Units;
        const double slope = (actor.elevation / double(Units) - camera.elevation) / depth;
        const auto wall = mapHitDepth(level, camera, direction, depth, slope, true);
        return (!wall || *wall >= depth) && firstScenery(level, camera, eyeXZ, direction, slope, true, distance).placement < 0;
    }

    std::optional<Int2> classicShotImpact(const Level &level, const Camera &camera)
    {
        // 4422 restores the previous sample when 3e82 enters a blocking cell.
        const double angle = std::round(camera.angle * 256.0 / std::numbers::pi) * std::numbers::pi / 256.0;
        const Int2 dir(MathUtils::roundToInt(32767 * std::cos(angle)),
                       MathUtils::roundToInt(32767 * std::sin(angle)));
        const auto step = [&](int speed) { return Int2((dir.x * speed) >> 16, (dir.y * speed) >> 16); };
        Int2 p = playerPosition(camera) + step(FirstShotStep);
        const double height = camera.elevation + 0.5;
        for (int i = 1; i < SightCells; ++i)
        {
            const Int2 next = p + step(ShotStep), cell = cellOf(next);
            if (level.blocksSight(cell.x, cell.y) || height <= 0.0 || height >= level.ceilingUnits / 100.0) return p;
            p = next;
        }
        return std::nullopt;
    }

    void missedShot(Level &level, const Camera &camera, bool freeLook, int scenery)
    {
        auto &actors = level.actors;
        const bool mirrored = actors.random.next(2) != 0; // 3e19 orients the effect before tracing.
        Int2 position;
        std::optional<double> hitHeight;
        if (freeLook)
        {
            // The DOS direction table scales speed by approximately one half.
            constexpr double range = (FirstShotStep + (SightCells - 1) * ShotStep) / (2.0 * Units);
            const Double2 start(camera.x, camera.y), forward = camera.forward();
            const double slope = std::tan(camera.pitch);
            std::optional<double> depth;
            if (scenery >= 0)
            {
                const auto &p = level.placements[scenery];
                const double propDepth = (Double2(p.x + 0.5, p.y + 0.5) - start).dot(forward);
                if (propDepth >= 0.0 && propDepth <= range) depth = propDepth;
            }
            else depth = mapHitDepth(level, camera, forward, range, slope, true);
            if (!depth) return;
            hitHeight = camera.elevation + 0.5 + *depth * slope;
            // Keep the quantized effect on the visible side of the surface.
            const Double2 point = start + forward * std::max(0.0, *depth - 1.0 / Units);
            position = {MathUtils::roundToInt(point.x * Units), MathUtils::roundToInt(point.y * Units)};
        }
        else
        {
            const auto hit = classicShotImpact(level, camera);
            if (!hit) return;
            position = *hit;
        }

        const bool automatic = actors.stats.automatic(actors.weapon.type);
        int item = automatic ? 41 : 40;
        int variant = actors.random.next(3);
        double elevation = automatic ? 0.30 : 0.50;
        if (actors.weapon.type == WeaponType::M30)
        {
            item = 49;
            variant = actors.stats.grenade;
            elevation = 0.20;
        }
        const int first = level.itemFlats[item];
        if (first < 0) return;
        const int flat = first + variant;
        if (hitHeight)
        {
            if (flat >= static_cast<int>(level.flats.size()) || level.flats[flat].frameCount <= 0) return;
            const double h = level.sprites[level.flats[flat].firstSprite].height / double(Units);
            elevation = std::clamp(*hitHeight - h * 0.5, 0.0, std::max(0.0, level.ceilingUnits / 100.0 - h));
        }
        level.addImpact(flat, position, elevation, mirrored);
    }

    void advance(Level &level, Actor &actor, int heading, int speed, EncounterEvents &events)
    {
        const double angle = heading * (std::numbers::pi / 256.0);
        // The DOS movement routine takes the high signed word of a 16-bit product.
        const auto component = [speed](double direction) {
            return (speed * MathUtils::roundToInt(32767.0 * direction)) >> 16;
        };
        const Int2 from = actor.position;
        const Int2 stride(component(std::sin(angle)), component(std::cos(angle)));
        Int2 next = from + stride;
        // Finish a short leg facing the waypoint, through the same collision checks as a full stride.
        if (actor.waypoint)
        {
            const Int2 remaining = *actor.waypoint - from;
            if (remaining.x * remaining.x + remaining.y * remaining.y <= stride.x * stride.x + stride.y * stride.y)
                next = *actor.waypoint;
        }
        const int radius = actor.wallRadius();
        for (const Int2 p : {next, Int2(next.x, from.y), Int2(from.x, next.y)})
        {
            if (p == from) continue;
            auto placement = checkEnemyPlacement(level, actor, p);
            if (placement.blocker && actor.type >= ActorType::Terminator)
            {
                if (const auto slot = level.openDoorAt(placement.blocker->x, placement.blocker->y))
                {
                    events.sounds.push_back(*slot);
                    placement = checkEnemyPlacement(level, actor, p);
                }
            }
            if (!placement.blocker)
            {
                actor.position = p;
                if (radius > 0) actor.elevation = placement.floorHeight;
                break;
            }
        }
        if (radius > 0)
        {
            // Keep a successful slide along the wall. Pick a new route if neither axis is free.
            if (actor.position == from) actor.waypoint.reset();
        }
        else if ((actor.position == from && actor.waypoint == next) ||
            (actor.type != ActorType::Seeker && (std::abs(actor.position.x - from.x) < std::abs(next.x - from.x) / 2 ||
                                                 std::abs(actor.position.y - from.y) < std::abs(next.y - from.y) / 2)))
        {
            actor.position = from;
            actor.waypoint.reset();
        }
    }

    // Signed displacement tables at DS:0dbe and 0dfe, in retail vertical coordinates.
    constexpr int8_t SeekerHover[] = {-1, -1, -2, -2, -3, -3, -2, -2, -1, -1, 0,  0,  0,  0,  1,  1,  2,  2, 3, 3, 2, 2,
                                      1,  1,  0,  0,  0,  0,  0,  0,  0,  0,  -1, -2, -2, -3, -3, -2, -1, 0, 0, 1, 1, 2,
                                      1,  1,  0,  -1, -1, -2, -1, -1, 0,  0,  1,  2,  3,  3,  2,  2,  1,  0, 0, 0};
    constexpr int8_t SkimmerHover[][16] = {{0, 1, 2, 3, 4, 5, 4, 3, 2, 1, 0, 0, 0, 0, 0, 0},
                                           {0, 0, 0, 1, 2, 3, 3, 2, 1, 0, 0, 0, 0, 0, 0, 0},
                                           {0, 0, 0, 0, 0, 1, 1, 2, 2, 3, 2, 2, 1, 1, 0, 0},
                                           {0, 0, 0, 1, 3, 5, 6, 5, 3, 1, 0, 0, 0, 0, 0, 0}};
    constexpr int SkimmerPatternCount = std::size(SkimmerHover);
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

void Rampage::ActorSystem::spawn(ActorType type, int x, int y, Edition edition)
{
    const size_t limit = edition == Edition::Demo ? DemoSpawnLimit : RetailSpawnLimit;
    if (instances.size() >= limit)
    {
        return;
    }
    const bool skimmer = type == ActorType::Skimmer;
    Actor &actor = instances.emplace_back();
    actor.type = type;
    actor.position = cellCenter({x, y});
    actor.health = actor.maxHealth();
    actor.elevation = skimmer ? 60 : 0;
    if (type >= ActorType::Terminator)
    {
        actor.heading = 0x118;
        actor.cooldown = actor.info().burst;
        actor.regenTicks = actor.info().regeneration;
        actor.frame = type == ActorType::MetaNode ? 0 : 2;
    }
    const auto &art = definitions[static_cast<int>(type)];
    const auto &def = art.animation;
    const int states = art.actionState < 0 ? def.stateCount : art.actionState;
    for (int i = 0; i < states; ++i)
    {
        actor.animation.addState(def.states[i].seconds, def.states[i].isLooping);
    }
    actor.animation.setStateIndex(Live);
    if (defeated[instances.size() - 1])
    {
        // On re-entry G.EXE restores the defeated bit at the original spawn position.
        actor.animation.setStateIndex(states > Debris ? Debris : Explosion);
        actor.animation.update(actor.animation.targetSeconds);
    }
}

int Rampage::Actor::lightRadius() const
{
    if (animation.currentStateIndex == Explosion && !animation.isFinished())
        return type == ActorType::Seeker && health >= info().deathThreshold ? 500 : 300;
    return animation.currentStateIndex == Live && pose == Attack && frame == 8 ? 500 : 0;
}

void Rampage::ActorSystem::restoreWallClearance(const Level &level)
{
    for (Actor &actor : instances)
    {
        const int radius = actor.wallRadius();
        if (radius == 0 || actor.animation.currentStateIndex != Live) continue;
        const auto placement = checkEnemyPlacement(level, actor, actor.position, true);
        if (!placement.blocker)
        {
            actor.elevation = placement.floorHeight;
            continue;
        }

        // Older saves could leave the center against or inside a wall. Only search the cell and its face neighbors.
        const Int2 cell = cellOf(actor.position);
        const Double2 start = Double2(actor.position.x, actor.position.y) / Units;
        const auto crossesBarrier = [&](Int2 at, Double2 end) {
            const auto barrier = blockingEdge(level, at);
            if (!barrier) return false;
            const auto &[a, b] = *barrier;
            return (b - a).cross(start - a) * (b - a).cross(end - a) < 0.0 && MathUtils::lineSegmentIntersection(start, end, a, b);
        };
        std::optional<Int2> best;
        int floor = 0;
        int bestDistance = Units * Units + 1;
        constexpr int spacing = Units / 16; // Same grid as the movement masks.
        for (int y = actor.position.y - Units; y <= actor.position.y + Units; y += spacing)
            for (int x = actor.position.x - Units; x <= actor.position.x + Units; x += spacing)
            {
                const Int2 p(x, y), delta = p - actor.position;
                const int distance = delta.x * delta.x + delta.y * delta.y;
                if (distance >= bestDistance) continue;
                const Int2 dest = cellOf(p);
                if (std::abs(dest.x - cell.x) + std::abs(dest.y - cell.y) > 1) continue;
                const auto candidate = checkEnemyPlacement(level, actor, p);
                if (candidate.blocker) continue;
                const Double2 end = Double2(x, y) / Units;
                if (crossesBarrier(cell, end) || (cell != dest && crossesBarrier(dest, end))) continue;
                best = p;
                bestDistance = distance;
                floor = candidate.floorHeight;
            }
        if (best)
        {
            actor.position = *best;
            actor.elevation = floor;
            actor.waypoint.reset();
        }
    }
}

Rampage::ActorView Rampage::ActorSystem::view(const Actor &actor, Int2 player) const
{
    const auto &def = definitions[static_cast<int>(actor.type)];
    int state = actor.animation.currentStateIndex;
    const ActorArt &art = state == Live && actor.exposed ? *def.exposed : static_cast<const ActorArt &>(def);
    int frame;
    int direction = 0;
    bool mirrored = false;
    if (state == Live && actor.type != ActorType::Seeker)
    {
        // 2db9 indexes this signed table by the relative viewing octant.
        constexpr int views[] = {0, -1, -2, -3, 4, 3, 2, 1};
        const int octant = ((actor.heading - bearing(actor.position, player) + 32) & 511) >> 6;
        direction = std::abs(views[octant]);
        mirrored = views[octant] < 0;
        if (actor.type == ActorType::Skimmer)
        {
            frame = actor.firing ? 5 : direction;
            direction = 0;
        }
        else
        {
            frame = actor.frame;
            if (actor.pose != Actor::Walk && actor.pose != Actor::Crouch && actor.pose != Actor::Dodge)
                state = art.actionState;
            if (state == art.actionState || actor.type == ActorType::MetaNode)
            {
                direction = 0;
                mirrored = false;
            }
        }
    }
    else
    {
        const auto &list = art.animation.keyframeLists[art.animation.states[state].keyframeListsIndex];
        const int tick = MathUtils::roundToInt(actor.animation.progressPercent * list.keyframeCount);
        frame = actor.animation.isLooping ? tick % list.keyframeCount : std::min(tick, list.keyframeCount - 1);
    }
    const int index = art.animation.getLinearizedKeyframeIndex(state, direction, frame);
    const bool human = actor.type == ActorType::Terminator || actor.type == ActorType::Infiltrator;
    const double scale = actor.animation.currentStateIndex == Debris ? 1.0 :
                         actor.type == ActorType::MetaNode ? 1.5 : human ? 0.75 : 1.0;
    double heightScale = scale;
    double elevation = actor.elevation;
    if (actor.animation.currentStateIndex == Live && state == art.actionState)
    {
        if (actor.type == ActorType::Terminator) elevation -= 14;
        else if (actor.exposed)
        {
            constexpr double actionOffset = 22.0;
            elevation -= actionOffset;
            if (frame < static_cast<int>(def.exposedFallFrames.size()))
            {
                const auto [padding, rows] = def.exposedFallFrames[frame];
                if (rows > 0)
                {
                    // Keep the retail top of the pose and fit all its visible rows down to the supporting floor.
                    const double top = (padding + rows) * scale - actionOffset;
                    heightScale = std::clamp(top, scale, rows * scale) / rows;
                    elevation = actor.elevation - padding * heightScale;
                }
            }
        }
        else if (actor.type == ActorType::MetaGuard) elevation -= 9;
    }
    return {art.firstSprite + index, mirrored, {scale, heightScale}, elevation};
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
        const Int2 center = cellCenter(cell);
        const int d = ArenaMathUtils::getApproximateEuclideanDistance(here, cell);
        if (center == actor.position || !clearSight(level, here, cell) ||
            (actor.wallRadius() > 0 && checkEnemyPlacement(level, actor, center).blocker))
        {
            continue;
        }
        if (evade ? (d < 2 || (best && random.next(2) == 0)) : (d > nearest))
        {
            continue;
        }
        nearest = d;
        previous = best;
        best = center;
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

int Rampage::ActorSystem::difficultyAmount(int amount) const
{
    // The retail ammo, repair, healing, kill-score and drop routines all use the same shifts.
    // Its overlapping bit tests cancel on Easy and Hard. Apply the selected shift once.
    return difficulty == 0 ? amount * 2 : difficulty == 2 ? amount / 2 : amount;
}

int Rampage::ActorSystem::dropAt(int cell) const
{
    const auto it = std::find_if(instances.begin(), instances.end(), [cell](const Actor &a) { return a.ammoDropCell == cell; });
    return it == instances.end() ? -1 : static_cast<int>(it - instances.begin());
}

std::optional<Rampage::PickupNotice> Rampage::ActorSystem::takeItem(Pickup item, int floor)
{
    // Retail 0d94 dispatches on the INF *ITEM number. Ammo rolls include both endpoints.
    const auto heal = [&](int amount, const char *text) -> std::optional<PickupNotice> {
        if (stats.health >= 100) return std::nullopt;
        stats.health = std::min(100, stats.health + difficultyAmount(amount));
        stats.score += 50 * (floor - 1);
        return PickupNotice{text, 2};
    };
    const auto repair = [&](int amount, const char *text) -> std::optional<PickupNotice> {
        if (stats.armor == PlayerStats::MaxArmor) return std::nullopt;
        for (size_t i = 0; i < stats.armor.size(); ++i)
        {
            stats.armor[i] = std::min(PlayerStats::MaxArmor[i], stats.armor[i] + difficultyAmount(amount));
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
        stats.ammo[PlayerStats::Shells] += difficultyAmount(1 + random.next(5));
        return PickupNotice{"SPAS SHELLS AQUIRED"};
    case Pickup::Bullets:
        stats.ammo[PlayerStats::Bullets] += difficultyAmount(10 + random.next(21));
        return PickupNotice{"AMMO AQUIRED"};
    case Pickup::Scatter:
        stats.ammo[PlayerStats::Scatter] += difficultyAmount(1 + random.next(4));
        return PickupNotice{"SCATTER GRENADES AQUIRED"};
    case Pickup::Concussion:
        stats.ammo[PlayerStats::Concussion] += difficultyAmount(1 + random.next(2));
        return PickupNotice{"CONCUSSION GRENADES AQUIRED"};
    case Pickup::HighExplosive:
        stats.ammo[PlayerStats::HighExplosive] += difficultyAmount(1 + random.next(2));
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
        // A distant Infiltrator resumes at the same position. Keep the door clear of its body while it sleeps.
        return (actor.active || actor.type == ActorType::Infiltrator) && actor.animation.currentStateIndex == Live &&
               touchesCell(actor.position, actor.wallRadius(), cell);
    });
}

void Rampage::ActorSystem::hitPlayer(int power, EncounterEvents &events)
{
    if (stats.cheats.noDamage) return; // Retail 405b exits before choosing an armor location.
    // 405b first applies the hit location's protection and armor, then carries excess damage to health.
    constexpr int lastRoll[] = {1, 4, 7, 19, 21, 23, 25, 27, 29, 31};
    constexpr int protection[] = {30, 20, 20, 45, 15, 15, 15, 15, 20, 20};
    const int roll = random.next(32);
    const int part = static_cast<int>(std::lower_bound(std::begin(lastRoll), std::end(lastRoll), roll) - lastRoll);
    const int damage = power - protection[part];
    if (damage < 0) return;
    events.playerHit = true; // 41ea also flashes on an exact match with the location's protection.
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
    if (seeker) actor.elevation -= contact ? 30 : 37;
    else if (actor.type == ActorType::Skimmer) actor.elevation = 5;
    else actor.elevation = actor.type == ActorType::Terminator ? -30 : actor.type == ActorType::Infiltrator ? -25 : 0;
    events.sounds.push_back(actor.info().deathSound);
    if (contact)
    {
        hitPlayer(50, events);
    }
    else
    {
        stats.score += difficultyAmount(actor.info().score);
        ++stats.kills[static_cast<size_t>(actor.type)];
        if (actor.type == ActorType::MetaNode) victoryTicks = 7;
    }
}

void Rampage::ActorSystem::moveEnemy(Level &level, Actor &actor, Int2 player, int range, EncounterEvents &events)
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
            advance(level, actor, actor.heading, 40, events);
            return;
        }
    }
    else if (actor.hoverPhase > 0)
    {
        const auto &pattern = SkimmerHover[actor.hoverPattern % SkimmerPatternCount];
        const int delta = pattern[actor.hoverPhase - 1];
        actor.elevation += actor.hoverPattern < SkimmerPatternCount ? delta : -delta;
        actor.hoverPhase = (actor.hoverPhase + 1) % (std::size(pattern) + 1);
    }
    if (!seeker && actor.hoverPhase == 0 && actor.seesPlayer && actor.cooldown > 0)
    {
        --actor.cooldown;
    }

    if (!actor.waypoint && !seeker && actor.seesPlayer && range <= 8 * Units)
    {
        if (actor.cooldown > 0 || !turnToward(actor, bearing(actor.position, player)))
        {
            return;
        }
        actor.firing = true;
        shoot(actor, events);
        const int roll = random.next();
        if (static_cast<int16_t>(roll) > 32000)
        {
            return;
        }
        actor.cooldown = 3 + (roll & 3);
        actor.waypoint = chooseWaypoint(level, actor, player, true);
        // The second set of pattern IDs plays the same displacements downwards.
        if (actor.elevation > 75) actor.hoverPattern = SkimmerPatternCount + random.nextIndex(SkimmerHover);
        else if (actor.elevation <= 30) actor.hoverPattern = random.nextIndex(SkimmerHover);
        else actor.hoverPattern = random.next(2 * SkimmerPatternCount);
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
        advance(level, actor, seeker ? desired : actor.heading, actor.info().speed, events);
    }
}

void Rampage::ActorSystem::shoot(const Actor &actor, EncounterEvents &events)
{
    const auto &info = actor.info();
    events.sounds.push_back(info.shotSound);
    if (random.next(101) <= info.accuracy)
        hitPlayer(info.minShot + random.next(info.maxShot - info.minShot), events);
}

void Rampage::ActorSystem::moveGroundEnemy(Level &level, Actor &actor, Int2 player, int range, EncounterEvents &events)
{
    const bool node = actor.type == ActorType::MetaNode;
    if (actor.cooldown > 0 && (actor.seesPlayer || actor.pose == Actor::Attack)) --actor.cooldown;

    // The CSM-101 sheds its disguise at half health, even if the same hit also knocks it down.
    if (actor.type == ActorType::Infiltrator && actor.health < 50 && !actor.exposed && actor.pose != Actor::Reveal)
    {
        actor.pose = Actor::Reveal;
        actor.frame = 0;
        events.sounds.push_back(27);
        return;
    }
    if (actor.pose == Actor::Reveal)
    {
        if (++actor.frame == 6)
        {
            actor.exposed = true;
            actor.pose = Actor::Walk;
            actor.frame = 2;
        }
        return;
    }
    if (actor.health < 0 && actor.pose != Actor::Down && actor.pose != Actor::Falling)
    {
        actor.pose = Actor::Falling;
        actor.frame = 0;
        events.sounds.push_back(actor.info().fallSound);
        return;
    }
    switch (actor.pose)
    {
    case Actor::Falling:
        if (++actor.frame == 2) actor.pose = Actor::Down;
        return;
    case Actor::Down:
        return;
    case Actor::Rising:
        if (++actor.frame == 4) { actor.pose = Actor::Walk; actor.frame = 2; }
        return;
    case Actor::Crouch:
    case Actor::Dodge:
        if (actor.frame == 2)
        {
            actor.frame = actor.pose == Actor::Crouch ? 0 : 1;
            return;
        }
        actor.pose = random.next(2) ? (actor.pose == Actor::Crouch ? Actor::Dodge : Actor::Crouch) : Actor::Walk;
        actor.frame = 2;
        return;
    case Actor::Attack:
    {
        if (!actor.seesPlayer) actor.cooldown = 0;
        if (actor.cooldown == 0)
        {
            if (actor.frame != (node ? 0 : 6))
            {
                if (--actor.frame == (node ? 3 : 8) && actor.seesPlayer) shoot(actor, events);
            }
            else
            {
                actor.pose = Actor::Walk;
                actor.frame = node ? 0 : 2;
                if (node) actor.cooldown = 10;
                else
                {
                    const int roll = random.next();
                    actor.cooldown = actor.info().burst + (roll & 31);
                    if (roll & 0x200) actor.pose = Actor::Crouch;
                }
            }
        }
        else if (node)
        {
            if (++actor.frame > 5) { actor.frame = 3; shoot(actor, events); }
        }
        else
        {
            ++actor.frame;
            if (actor.frame != 8 && random.next(2)) actor.frame = 9;
            if (actor.frame == 8 || actor.frame > 9)
            {
                actor.frame = 8;
                shoot(actor, events);
            }
        }
        return;
    }
    default: break;
    }

    if (node) actor.frame = (actor.frame + 1) % 6;
    else if (actor.frame != 2 || actor.waypoint) actor.frame = actor.frame == 10 ? 2 : actor.frame + 1;
    if (!actor.waypoint && actor.seesPlayer && range <= 8 * Units)
    {
        actor.heading = bearing(actor.position, player);
        if (actor.cooldown == 0 && actor.frame == (node ? 0 : 2))
        {
            actor.pose = Actor::Attack;
            actor.frame = node ? 0 : 6;
            actor.cooldown = actor.info().burst + random.next(8);
        }
        return;
    }
    if (!actor.waypoint) actor.waypoint = chooseWaypoint(level, actor, player, false);
    if (actor.waypoint)
    {
        actor.heading = bearing(actor.position, *actor.waypoint);
        if (!node && actor.frame == 2)
        {
            const int roll = random.next();
            if (roll <= 300)
            {
                actor.pose = (roll & 1) ? Actor::Dodge : Actor::Crouch;
                return;
            }
        }
        advance(level, actor, actor.heading, actor.info().speed, events);
    }
}

void Rampage::ActorSystem::step(Level &level, const Camera &camera, EncounterEvents &events,
                              bool freeLook, bool triggerHeld)
{
    muzzleFlash = false;
    if (victoryTicks >= 0)
    {
        if (victoryTicks > 0) --victoryTicks;
        for (Actor &actor : instances)
            if (actor.animation.currentStateIndex == Explosion) actor.animation.update(Tick);
        ++ticks;
        return;
    }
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
        const int range = ArenaMathUtils::getApproximateEuclideanDistance(actor.position, player); // Retail 3d8b.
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
            actor.active = range <= ActiveRange;
            actor.elevation = -18;
            continue;
        }
        if (actor.regenTicks > 0 && --actor.regenTicks == 0)
        {
            actor.regenTicks = actor.info().regeneration;
            if (actor.health < actor.maxHealth())
            {
                const int before = actor.health;
                actor.health = std::min(actor.maxHealth(), before + 2);
                if (before < 0 && actor.health >= 0)
                {
                    actor.pose = Actor::Rising;
                    actor.frame = 2;
                }
            }
        }
        if (actor.type == ActorType::Infiltrator)
            actor.seesPlayer = range <= ActiveRange && infiltratorSeesPlayer(level, camera, actor);
        else
            actor.seesPlayer = range <= SightCells * Units && clearSight(level, cell, cellOf(actor.position));
        if (actor.seesPlayer)
        {
            contact = true;
            if (!actor.announced)
            {
                events.sounds.push_back(actor.info().alertSound);
                actor.announced = true;
            }
        }
        if (range > ActiveRange)
        {
            actor.active = false;
            actor.announced = false;
        }
        else if (!actor.active)
        {
            actor.active = true;
            actor.waypoint.reset();
            if (actor.type >= ActorType::Terminator) actor.cooldown = actor.info().burst;
        }
        else
        {
            if (actor.waypoint == actor.position) actor.waypoint.reset();
            if (actor.type < ActorType::Terminator) moveEnemy(level, actor, player, range, events);
            else moveGroundEnemy(level, actor, player, range, events);
        }
    }
    if (contact != (combatMusic != 0))
    {
        combatMusic = contact ? 1 + random.next(4) : 0;
        events.music = combatMusic;
    }
    ++ticks;
    stats.ammo[PlayerStats::Charge] = std::min(1000, stats.ammo[PlayerStats::Charge] + 11);
    weapon.update();
    if (stats.health > 0)
    {
        const int state = weapon.animation.currentStateIndex;
        const double seconds = weapon.animation.currentSeconds;
        // fire() emits the first shot. Retail 2ef0 fires the remaining burst rounds as each muzzle frame begins.
        if (state == EquippedWeapon::Firing && (weapon.type == WeaponType::Uzi || weapon.type == WeaponType::HK95))
            fireRound(level, camera, freeLook, events);
        else if (state == EquippedWeapon::Ready && triggerHeld && stats.automatic(weapon.type))
            fire(level, camera, freeLook, events);
        else if (state == EquippedWeapon::Reloading)
        {
            if (weapon.type == WeaponType::Spas && seconds == 0) events.sounds.push_back(25);
            if (weapon.type == WeaponType::M30 && seconds == Tick) events.sounds.push_back(26);
        }
    }
}

Rampage::ActorSystem::Target Rampage::ActorSystem::aim(const Level &level, const Camera &camera, bool freeLook) const
{
    const Int2 player = playerPosition(camera);
    const Double2 eyeXZ = freeLook ? Double2(camera.x, camera.y) * Units : Double2(player.x, player.y);
    const Double2 forward = camera.forward(), right = forward.rightPerp();
    const double eye = (camera.elevation + 0.5) * Units;
    const double slope = freeLook ? std::tan(camera.pitch) : 0.0;
    Target target;
    // Include cover out to any visible Infiltrator beyond the original weapon range.
    double maxDepth = SightCells * Units;
    for (const Actor &actor : instances)
    {
        if (actor.type != ActorType::Infiltrator || !actor.active || actor.animation.currentStateIndex != Live) continue;
        const Double2 diff = Double2(actor.position.x, actor.position.y) - eyeXZ;
        maxDepth = std::max(maxDepth, diff.dot(forward) + 1.0);
    }
    const auto coverHit = firstScenery(level, camera, eyeXZ, forward, slope, freeLook, maxDepth);
    target.scenery = coverHit.placement;
    double nearest = maxDepth;
    for (int i = 0; i < static_cast<int>(instances.size()); ++i)
    {
        const Actor &actor = instances[i];
        const bool infiltrator = actor.type == ActorType::Infiltrator;
        const bool classicPixelAim = !freeLook && (infiltrator || actor.pose == Actor::Down);
        if (!actor.active || actor.animation.currentStateIndex != Live ||
            ArenaMathUtils::getApproximateEuclideanDistance(actor.position, player) > (infiltrator ? ActiveRange : SightCells * Units))
        {
            continue;
        }
        const Double2 diff = Double2(actor.position.x, actor.position.y) - eyeXZ;
        const double depth = diff.dot(forward);
        if (depth <= 0.0 || depth >= nearest || (!infiltrator && depth >= SightCells * Units))
        {
            continue;
        }
        const auto facing = view(actor, player);
        const Sprite &sprite = level.sprites[facing.sprite];
        const int column = MathUtils::floorToInt(sprite.width * 0.5 - diff.dot(right) / facing.scale.x);
        if (column < 0 || column >= sprite.width)
        {
            continue;
        }
        if (!freeLook && !classicPixelAim)
        {
            // 29ef requires the enemy sight flag as well as a visible sprite in the centre column.
            const Double2 start(camera.x, camera.y);
            if (!clearSight(level, cellOf(player), cellOf(actor.position)) ||
                level.crossesDiagonal(start, start + forward * (depth / Units))) continue;
        }
        const int u = facing.mirrored ? sprite.width - column - 1 : column;
        // Classic targeting checks the center column. Free look also tests the aimed elevation.
        const int v = MathUtils::floorToInt(sprite.height + (facing.elevation - (eye + depth * slope)) / facing.scale.y);
        const int first = freeLook ? v : 0, end = freeLook ? v + 1 : sprite.height;
        int covered = 0;
        bool visible = false;
        for (int y = std::max(0, first); y < std::min(sprite.height, end); ++y)
        {
            if (sprite.pixels[y * sprite.width + u] == 0) continue;
            const double height = facing.elevation + (sprite.height - y - 0.5) * facing.scale.y;
            if (target.scenery >= 0 && coverHit.depth < depth)
            {
                const auto &p = level.placements[target.scenery];
                const auto &cover = level.sprites[level.scenerySprite(p.flat)];
                const double h = eye + (height - eye) * coverHit.depth / depth;
                const int row = MathUtils::floorToInt(cover.height - (h - p.elevation * Units) / level.flats[p.flat].scale());
                if (freeLook || (row >= 0 && row < cover.height && cover.pixels[row * cover.width + coverHit.column]))
                {
                    ++covered;
                    continue;
                }
            }
            if (classicPixelAim)
            {
                // Classic can hit an exposed part of a downed enemy under furniture or an Infiltrator around cover.
                const double aimedSlope = (height - eye) / depth;
                bool blocksWholeColumn = false;
                const auto wall = mapHitDepth(level, camera, forward, depth / Units, aimedSlope, true, &blocksWholeColumn);
                if (blocksWholeColumn) break;
                if (wall && *wall < depth / Units) continue;
                if (firstScenery(level, camera, eyeXZ, forward, aimedSlope, true, depth).placement >= 0) continue;
            }
            visible = true;
            if (classicPixelAim) break;
        }
        // 2a42 rejects a classic target when a quarter of its projected column is covered.
        if (visible && (classicPixelAim || covered * 4 < sprite.height))
        {
            nearest = depth;
            target.actor = i;
        }
    }
    if (target.actor >= 0 || coverHit.depth >= SightCells * Units) target.scenery = -1;
    if (freeLook && (target.actor >= 0 || target.scenery >= 0))
    {
        // All Modern targets lie on one crosshair ray. Only the nearest opaque sprite needs a map trace.
        const double depth = (target.actor >= 0 ? nearest : coverHit.depth) / Units;
        const auto obstruction = mapHitDepth(level, camera, forward, depth, slope, true);
        if (obstruction && *obstruction < depth) return {};
    }
    return target;
}

void Rampage::ActorSystem::fire(Level &level, const Camera &camera, bool freeLook, EncounterEvents &events)
{
    if (weapon.animation.currentStateIndex != EquippedWeapon::Ready || stats.health == 0 || victoryTicks >= 0) return;
    if (!fireRound(level, camera, freeLook, events)) return;
    weapon.animation.setStateIndex(EquippedWeapon::Firing);
    weapon.animation.setNextStateIndex(weapon.info().reloadFrames > 0 ? EquippedWeapon::Reloading : EquippedWeapon::Ready);
}

bool Rampage::ActorSystem::fireRound(Level &level, const Camera &camera, bool freeLook, EncounterEvents &events)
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
    muzzleFlash = true;
    auto &accuracy = stats.accuracy[static_cast<size_t>(weapon.type)];
    ++accuracy.shots;
    const auto &gun = weapon.info();
    const auto target = aim(level, camera, freeLook);
    if (target.actor >= 0)
    {
        ++accuracy.hits;
        hitEnemy(level, instances[target.actor], freeLook, events);
    }
    else
    {
        bool broken = false;
        if (target.scenery >= 0)
        {
            const auto &p = level.placements[target.scenery];
            const auto &flat = level.flats[p.flat];
            // 433d compares one shot's weapon-table roll with H, including for the PPC and all three grenades.
            if (p.flat <= 64 && flat.threshold > 0 && gun.minDamage + random.next(gun.maxDamage - gun.minDamage + 1) >= flat.threshold)
            {
                const double elevation = flat.elevation;
                broken = level.destroyScenery(p.key(level.width));
                if (broken)
                {
                    if (flat.sound >= 0 && flat.sound < 255) events.sounds.push_back(flat.sound);
                    if (flat.debris > 0) level.addImpact(flat.debris, cellCenter({p.x, p.y}), elevation);
                }
            }
        }
        if (!broken) missedShot(level, camera, freeLook, target.scenery);
    }
    events.sounds.push_back(ppc && stats.watts <= 100 ? 40 : gun.sound);
    return true;
}

void Rampage::ActorSystem::hitEnemy(Level &level, Actor &target, bool freeLook, EncounterEvents &events)
{
    // Retail damage routine 2aa3. Zero HP is still alive.
    int low = weapon.info().minDamage, high = weapon.info().maxDamage;
    if (weapon.type == WeaponType::M30)
    {
        constexpr int minima[] = {50, 75, 100}, maxima[] = {100, 150, 200};
        low = minima[stats.grenade];
        high = maxima[stats.grenade];
    }
    const int damage = weapon.type == WeaponType::Vtec ? stats.watts : low + random.next(high - low + 1);
    const int healthDamage = std::max(0, damage - target.info().resistance);
    const bool shield = target.type == ActorType::MetaNode;
    const bool vulnerable = !shield || (weapon.type == WeaponType::Vtec && stats.vtecParts.all());
    const bool penetrated = vulnerable && damage >= target.info().resistance;
    if (shield)
        level.addImpact(level.itemFlats[18] + (penetrated ? 4 : 3), target.position, target.elevation / double(Units), random.next(2) != 0);
    if (!vulnerable) return;
    if (penetrated)
    {
        // 2b76 creates a spark or the selected grenade animation on the single targeted actor.
        const bool grenade = weapon.type == WeaponType::M30;
        const int first = level.itemFlats[grenade ? 49 : 40];
        const double elevation = target.elevation == 0 ? 0.40 : target.elevation / double(Units);
        if (first >= 0)
        {
            const bool mirrored = random.next(2) != 0; // Preserve the retail roll even on a glancing hit.
            if (!freeLook || healthDamage > 0)
                level.addImpact(first + (grenade ? stats.grenade : 0), target.position, grenade ? 0.20 : elevation, mirrored);
        }
    }
    target.health -= healthDamage;
    target.waypoint.reset();
    if (damage >= target.info().resistance && target.pose == Actor::Attack) target.cooldown = 0;
    if (target.health < 0 && !target.dropped)
    {
        target.dropped = true;
        const Int2 pos = cellOf(target.position);
        const int cell = pos.y * level.width + pos.x;
        const int ammoItem = target.info().ammoDrop;
        if (ammoItem && random.next(100) <= difficultyAmount(5 * level.number) && level.itemFlats[ammoItem] >= 0 &&
            (level.walls[cell] == 0 || level.enemySpawnAt(cell)) && dropAt(cell) < 0)
            target.ammoDropCell = cell;
    }
    if (target.health < target.info().deathThreshold)
    {
        destroy(target, false, events);
    }
}
