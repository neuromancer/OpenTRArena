#pragma once

#include <array>
#include <vector>

#include "Level.h"

namespace Rampage
{
    // Floor and ceiling spans use a separate falloff. Only cardinal wall faces receive backlighting penalties.
    enum class LitSurface { Horizontal, TwoSided, North, East, South, West, Count };

    struct SceneLighting
    {
        static constexpr int Extent = 128, ShadeCount = 13;
        using ShadeTable = std::array<uint8_t, (ShadeCount + 1) * PaletteLength>;
        static ShadeTable makeShadeTable(const Palette &palette);
        static int mapSize(LitSurface surface) { return surface == LitSurface::Horizontal ? Extent * 4 : Extent; }

        std::array<std::vector<uint8_t>, static_cast<int>(LitSurface::Count)> maps;
        bool update(const Level &level, Int2 player, Int2 origin);
        int spriteShade(Int2 position) const;

      private:
        std::vector<LevelLight> lights, fixtures;
        int fixtureSector = -1;
        Int2 mapOrigin{};
    };
}
