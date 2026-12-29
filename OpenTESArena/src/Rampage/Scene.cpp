#include "Scene.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "../Math/MathUtils.h"
#include "../Rendering/RenderCamera.h"

Double2 Rampage::Camera::forward() const
{
    return {std::cos(angle), std::sin(angle)};
}

RenderCamera Rampage::Camera::toRenderCamera(double verticalFov, double aspectRatio) const
{
    RenderCamera camera;
    camera.init(mapToWorld(x, y, elevation + 0.5), MathUtils::radToDeg(angle), MathUtils::radToDeg(pitch),
                verticalFov, aspectRatio, 1.0);
    return camera;
}

void Rampage::turnCamera(Camera &camera, double yawDelta, double pitchDelta, double pitchLimit)
{
    camera.angle = std::remainder(camera.angle - yawDelta, 2.0 * std::numbers::pi);
    camera.pitch = std::clamp(camera.pitch + pitchDelta, -pitchLimit, pitchLimit);
}

int Rampage::moveCamera(const Level &level, Camera &camera, double forward, double sideways)
{
    constexpr double radius = 0.16;
    const Double2 direction = camera.forward();
    // Retail fdcc rounds the heading to the nearest cardinal and checks that adjacent MAP1 cell.
    const bool facingX = std::abs(direction.x) >= std::abs(direction.y);
    const int aheadX = static_cast<int>(camera.x) + (facingX ? (direction.x > 0 ? 1 : -1) : 0);
    const int aheadY = static_cast<int>(camera.y) + (facingX ? 0 : (direction.y > 0 ? 1 : -1));
    int stairs = 0;
    const auto canStand = [&](double x, double y) {
        const Int2 position(static_cast<int>(x * ActorSystem::Units), static_cast<int>(y * ActorSystem::Units));
        if (level.blocksMovementMask(position, false)) return false;
        for (double cy : {y - radius, y + radius})
        {
            for (double cx : {x - radius, x + radius})
            {
                const int mx = MathUtils::floorToInt(cx), my = MathUtils::floorToInt(cy);
                if (level.blocksActor(mx, my, camera.elevation, false))
                {
                    if (forward > 0 && mx == aheadX && my == aheadY) stairs = level.stairDirection(mx, my);
                    return false;
                }
            }
        }
        return true;
    };
    const Double2 delta = direction * forward + direction.rightPerp() * sideways;
    const double x = camera.x + delta.x, y = camera.y + delta.y;
    // Retail f4c4 tries the combined displacement first so the player can slide along a diagonal.
    if (x != camera.x && y != camera.y && canStand(x, y))
    {
        camera.x = x;
        camera.y = y;
    }
    else
    {
        if (canStand(x, camera.y)) camera.x = x;
        if (stairs == 0 && canStand(camera.x, y)) camera.y = y;
    }
    const int cellX = static_cast<int>(camera.x), cellY = static_cast<int>(camera.y);
    if (level.wallType(cellX, cellY) == ArenaVoxelType::Raised)
    {
        const auto box = level.platform(cellX, cellY);
        camera.elevation = box.bottom <= camera.elevation + 0.60 ? box.top : 0.0;
    }
    else camera.elevation = 0.0;
    return stairs;
}

std::optional<int> Rampage::Level::openDoorAt(int x, int y)
{
    const auto it = doors.find(y * width + x);
    if (!contains(x, y) || it == doors.end() || it->second.stateType != VoxelDoorAnimationStateType::Closed)
        return std::nullopt;
    auto &door = it->second;
    // Retail starts at frame one and immediately allows movement.
    door.setStateType(VoxelDoorAnimationStateType::Opening);
    door.update(ActorSystem::Tick);
    ++wallRevision;
    return 31 + static_cast<int>(door.type);
}

std::optional<int> Rampage::openDoor(Level &level, const Camera &camera)
{
    const Double2 start(camera.x, camera.y);
    const Double2 forward = camera.forward();
    for (int step = 1; step <= 15; ++step)
    {
        const double d = step / 10.0;
        const int x = MathUtils::floorToInt(camera.x + forward.x * d);
        const int y = MathUtils::floorToInt(camera.y + forward.y * d);
        if (!level.contains(x, y))
        {
            break;
        }
        if (level.isDoor(x, y))
        {
            if (level.crossesDiagonal(start, start + forward * d)) break;
            if (const auto slot = level.openDoorAt(x, y)) return slot;
        }
        else if (level.wallTexture(x, y) >= 0 && level.blocksActor(x, y, camera.elevation, false))
        {
            break;
        }
    }
    return std::nullopt;
}

void Rampage::Level::update(const Camera &player, double dt, EncounterEvents &events, bool freeLook, bool triggerHeld)
{
    using State = VoxelDoorAnimationStateType;
    const Int2 cell(static_cast<int>(player.x), static_cast<int>(player.y));
    elapsed += dt;
    while (elapsed >= ActorSystem::Tick && actors.stats.health > 0)
    {
        elapsed -= ActorSystem::Tick;
        // 086d plays the M-30 detonation on the update after its impact appears.
        const int grenade = itemFlats[49];
        if (grenade >= 0 && std::any_of(impacts.begin(), impacts.end(), [grenade](const Impact &impact) {
            return impact.frame == 0 && impact.flat >= grenade && impact.flat < grenade + 3;
        })) events.sounds.push_back(9);
        for (auto &impact : impacts) ++impact.frame;
        std::erase_if(impacts, [&](const Impact &impact) { return impact.frame >= flats[impact.flat].frameCount; });
        for (auto &[index, door] : doors)
        {
            if (door.stateType == State::Closed) continue;
            // Retail ce0b keeps an activated door open within two cells along both axes.
            const bool near = std::abs(cell.x - door.x) <= 2 && std::abs(cell.y - door.z) <= 2;
            // 2786 also clears the closing flag as a live enemy moves through the doorway.
            const bool occupied = near || actors.occupiesCell({door.x, door.z});
            if (door.stateType == State::Closing && occupied) door.setStateType(State::Opening);
            if (door.stateType != State::Open)
            {
                door.update(ActorSystem::Tick);
                if (door.frame() == Door::LastFrame)
                {
                    door.setStateType(State::Open);
                }
                else if (door.frame() == 0)
                {
                    door.setStateType(State::Closed);
                    ++wallRevision;
                    if (door.type == ArenaDoorType::Swinging) events.sounds.push_back(35);
                }
            }
            if (door.stateType == State::Open && !occupied)
            {
                door.setStateType(State::Closing);
                if (door.type != ArenaDoorType::Swinging) events.sounds.push_back(35 + static_cast<int>(door.type));
            }
        }
        actors.step(*this, player, events, freeLook, triggerHeld);
    }
}
