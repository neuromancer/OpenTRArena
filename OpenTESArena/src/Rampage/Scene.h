#pragma once

#include <array>
#include <cstdint>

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
    // Returns the opening sound from the level definitions, or an empty name.
    std::string openDoor(Level &level, const Camera &camera);
} // namespace Rampage
