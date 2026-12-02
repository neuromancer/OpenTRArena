#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "Level.h"

namespace Rampage
{
    constexpr int ScreenWidth = 320, ScreenHeight = 200;
    using Frame = std::array<uint32_t, ScreenWidth * ScreenHeight>;

    struct Camera
    {
        double x, y, angle;
        double pitch = 0.0;
    };

    void turnCamera(Camera &camera, double yawDelta, double pitchDelta, double pitchLimit);
    void moveCamera(const Level &level, Camera &camera, double forward, double sideways);
    // Returns the retail sound slot when a closed door starts opening.
    std::optional<int> openDoor(Level &level, const Camera &camera);
} // namespace Rampage
