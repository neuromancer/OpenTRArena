#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "Level.h"
#include "../Rendering/ArenaRenderUtils.h"

struct RenderCamera;

namespace Rampage
{
    constexpr int ScreenWidth = ArenaRenderUtils::SCREEN_WIDTH;
    constexpr int ScreenHeight = ArenaRenderUtils::SCREEN_HEIGHT;
    using Frame = std::array<uint32_t, ScreenWidth * ScreenHeight>;

    // At the DOS starting heading, +map X is ahead and -map Y is on the right.
    constexpr Double3 mapToWorld(double mapX, double mapY, double elevation)
    {
        return {mapY, elevation, mapX};
    }

    struct Camera
    {
        double x, y;
        double angle; // Map-space radians from +X toward +Y.
        double pitch = 0.0, elevation = 0.0;

        Double2 forward() const;
        RenderCamera toRenderCamera(double verticalFov, double aspectRatio) const;
    };

    void turnCamera(Camera &camera, double yawDelta, double pitchDelta, double pitchLimit);
    // Returns the floor offset when forward movement meets the stair wall the player faces.
    int moveCamera(const Level &level, Camera &camera, double forward, double sideways);
    // Returns the retail sound slot when a closed door starts opening.
    std::optional<int> openDoor(Level &level, const Camera &camera);
} // namespace Rampage
