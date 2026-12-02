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
                if (!level.contains(mx, my) || level.wallTexture(mx, my) >= 0)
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

std::string Rampage::openDoor(Level &level, const Camera &camera)
{
    for (double d = 0.1; d <= 1.5; d += 0.1)
    {
        const int x = static_cast<int>(std::floor(camera.x + std::cos(camera.angle) * d));
        const int y = static_cast<int>(std::floor(camera.y + std::sin(camera.angle) * d));
        if (!level.contains(x, y))
        {
            break;
        }
        const int texture = level.wallTexture(x, y);
        if (texture < 0)
        {
            continue;
        }
        if (level.isDoor(x, y))
        {
            level.walls[y * level.width + x] = 0;
            ++level.wallRevision;
            const auto type = level.doorTypes.find(texture);
            if (type != level.doorTypes.end())
            {
                return level.sounds[31 + type->second];
            }
        }
        break;
    }
    return {};
}
