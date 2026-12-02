#include "Scene.h"

#include <algorithm>
#include <cmath>
#include <numbers>

void Rampage::turnCamera(Camera &camera, double yawDelta, double pitchDelta, double pitchLimit)
{
    camera.angle = std::remainder(camera.angle + yawDelta, 2.0 * std::numbers::pi);
    camera.pitch = std::clamp(camera.pitch + pitchDelta, -pitchLimit, pitchLimit);
}

void Rampage::moveCamera(const Level &level, Camera &camera, double forward, double sideways)
{
    constexpr double radius = 0.16;
    const auto canStand = [&level](double x, double y) {
        for (double cy : {y - radius, y + radius})
        {
            for (double cx : {x - radius, x + radius})
            {
                const int mx = static_cast<int>(std::floor(cx)), my = static_cast<int>(std::floor(cy));
                if (level.blocksActor(mx, my))
                {
                    return false;
                }
            }
        }
        return true;
    };
    const double dx = std::cos(camera.angle), dy = std::sin(camera.angle);
    const double x = camera.x + forward * dx - sideways * dy;
    const double y = camera.y + forward * dy + sideways * dx;
    if (canStand(x, camera.y))
    {
        camera.x = x;
    }
    if (canStand(camera.x, y))
    {
        camera.y = y;
    }
}

std::optional<int> Rampage::openDoor(Level &level, const Camera &camera)
{
    const Double2 forward(std::cos(camera.angle), std::sin(camera.angle));
    for (int step = 1; step <= 15; ++step)
    {
        const double d = step / 10.0;
        const int x = static_cast<int>(std::floor(camera.x + forward.x * d));
        const int y = static_cast<int>(std::floor(camera.y + forward.y * d));
        if (!level.contains(x, y))
        {
            break;
        }
        if (level.isDoor(x, y))
        {
            auto &door = level.doors.at(y * level.width + x);
            if (door.stateType == VoxelDoorAnimationStateType::Closed)
            {
                // Retail 07a7 sets frame one immediately. Movement and sight can pass from this frame.
                door.setStateType(VoxelDoorAnimationStateType::Opening);
                door.update(ActorSystem::Tick);
                ++level.wallRevision;
                return 31 + static_cast<int>(door.type);
            }
        }
        else if (level.wallTexture(x, y) >= 0)
        {
            break;
        }
    }
    return std::nullopt;
}

void Rampage::Level::update(const Camera &player, double dt, EncounterEvents &events)
{
    using State = VoxelDoorAnimationStateType;
    const Int2 cell(static_cast<int>(player.x), static_cast<int>(player.y));
    elapsed += dt;
    while (elapsed >= ActorSystem::Tick && actors.playerHealth > 0)
    {
        elapsed -= ActorSystem::Tick;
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
        actors.step(*this, player, events);
    }
}
