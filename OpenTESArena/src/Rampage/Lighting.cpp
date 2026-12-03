#include "Lighting.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <limits>

#include "../Assets/ExeUnpacker.h"
#include "../Math/ArenaMathUtils.h"
#include "components/utilities/Bytes.h"
#include "components/vfs/manager.hpp"

namespace
{
    using namespace Rampage;

    // G.EXE b7f3 shades walls and sprites in integer steps after the inner half of the radius.
    int wallShade(int d, int radius)
    {
        const int half = radius / 2;
        return d < half ? 0 : std::min(12, 1 + (d - half) / std::max(1, half / 13));
    }

    bool readRetailShades(SceneLighting::ShadeTable &table)
    {
        const auto stream = VFS::Manager::get().openCaseInsensitive("G.EXE");
        if (!stream) return false;
        const std::vector<uint8_t> file(std::istreambuf_iterator<char>(*stream), {});
        if (file.size() < 0x40 || file.size() > std::numeric_limits<int>::max()) return false;
        const int length = static_cast<int>(file.size());
        const auto *data = file.data();
        if (data[0] != 'M' || data[1] != 'Z') return false;
        const int header = Bytes::getLE16(data + 8) * 16;
        // ab2d copies the 13 rows from segment 153f of the retail load module.
        constexpr int offset = 0x153f0, bytes = SceneLighting::ShadeCount * PaletteLength;
        const uint8_t *rows;
        std::vector<uint8_t> module;
        if (std::memcmp(data + 0x1e, "PKLITE", 6) == 0)
        {
            // The CD's PKLITE 1.12 stub starts its unencrypted large-model stream 0x29 paragraphs into the module.
            const int start = header + 0x290;
            if (Bytes::getLE16(data + 0x1c) != 0x210c || start >= length) return false;
            module.resize(offset + bytes);
            if (ExeUnpacker::decode({data + start, length - start}, module, false) != offset + bytes) return false;
            rows = module.data() + offset;
        }
        else
        {
            if (header + offset + bytes > length) return false;
            rows = data + header + offset;
        }
        for (int i = 0; i < PaletteLength; ++i)
            if (rows[i] != i) return false;
        std::copy_n(rows, bytes, table.begin());
        return true;
    }

}

Rampage::SceneLighting::ShadeTable Rampage::SceneLighting::makeShadeTable(const Palette &palette)
{
    ShadeTable table;
    constexpr int dark = 0x70;
    std::fill(table.begin() + ShadeCount * PaletteLength, table.end(), dark);
    if (readRetailShades(table)) return table;
    // Installations with just the archive and map reconstruct close shades from BITENG.COL.
    // The reserved colours in BITENG retain their indices at every surface light level.
    const auto fixed = [](int i) {
        return i < 16 || (i >= 26 && i <= 31) || (i >= 62 && i <= 63) || (i >= 94 && i <= 99) ||
               (i >= 113 && i <= 115) || (i >= 158 && i <= 159) || (i >= 222 && i <= 223) || i >= 251;
    };
    for (int i = 0; i < PaletteLength; ++i)
    {
        table[i] = static_cast<uint8_t>(i);
        for (int shade = 1; shade < ShadeCount; ++shade)
        {
            int best = i;
            if (!fixed(i))
            {
                const auto channel = [shade](int from, int to) { return (from * (ShadeCount - shade) + to * shade) / ShadeCount; };
                const int r = channel(palette[i].r, palette[dark].r), g = channel(palette[i].g, palette[dark].g);
                const int b = channel(palette[i].b, palette[dark].b);
                int nearest = std::numeric_limits<int>::max();
                for (int j = 16; j < PaletteLength; ++j)
                {
                    if (fixed(j)) continue;
                    const int dr = palette[j].r - r, dg = palette[j].g - g, db = palette[j].b - b;
                    const int error = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
                    if (error < nearest) { nearest = error; best = j; }
                }
            }
            table[shade * PaletteLength + i] = static_cast<uint8_t>(best);
        }
    }
    return table;
}

bool Rampage::SceneLighting::update(const Level &level, Int2 player, Int2 origin)
{
    std::vector<LevelLight> active{{player, level.actors.muzzleFlash ? 1500 : 1100}};
    // e1aa refreshes the nearby fixture list when the sum of the player's four-cell sector coordinates changes.
    const int sector = (player.x >> 9) + (player.y >> 9);
    if (sector != fixtureSector)
    {
        fixtures.clear();
        for (const LevelLight &fixture : level.lights)
            if (ArenaMathUtils::getApproximateEuclideanDistance(player, fixture.position) < 2048) fixtures.push_back(fixture);
        fixtureSector = sector;
    }
    active.insert(active.end(), fixtures.begin(), fixtures.end());
    const size_t limit = active.size() + 32; // e146 allocates temporary lights from a separate 32-entry pool.
    const auto effect = [&](Int2 position, int radius) {
        if (radius && active.size() < limit) active.push_back({position, radius});
    };
    for (const auto &impact : level.impacts) effect(impact.position, level.impactLightRadius(impact.flat));
    for (const Actor &actor : level.actors.instances)
        if (actor.active) effect(actor.position, actor.lightRadius());
    if (active == lights && origin == mapOrigin) return false;
    lights = std::move(active);
    mapOrigin = origin;

    for (int i = 0; i < static_cast<int>(maps.size()); ++i)
    {
        const auto surface = static_cast<LitSurface>(i);
        const int size = mapSize(surface);
        maps[i].assign(size * size, surface == LitSurface::Horizontal ? 13 : 12);
    }
    // Both renderers sample this grid in floating-origin coordinates. Wall end shades are interpolated along a face.
    for (const LevelLight &light : lights)
    {
        for (int samples : {1, 4})
        {
            const int step = ActorSystem::Units / samples, size = Extent * samples;
            const int left = std::max(0, (light.position.x - light.radius) / step);
            const int top = std::max(0, (light.position.y - light.radius) / step);
            const int right = std::min(level.width * samples, (light.position.x + light.radius) / step);
            const int bottom = std::min(level.height * samples, (light.position.y + light.radius) / step);
            for (int z = top; z <= bottom; ++z)
            {
                for (int x = left; x <= right; ++x)
                {
                    const Int2 point(x * step, z * step);
                    const int d = ArenaMathUtils::getApproximateEuclideanDistance(point, light.position);
                    if (d >= light.radius) continue;
                    const int index = ((z - origin.y * samples) & (size - 1)) * size + ((x - origin.x * samples) & (size - 1));
                    if (samples == 4)
                    {
                        // de26 keeps the brightest source on the floor, fading to the solid dark row beyond its radius.
                        auto &shade = maps[static_cast<int>(LitSurface::Horizontal)][index];
                        const int half = light.radius / 2;
                        shade = std::min<int>(shade, std::max(0, (d - half) * 13 / half));
                    }
                    else
                    {
                        const int shade = wallShade(d, light.radius);
                        // b825 marks lights behind a cardinal face. Diagonals and two-sided surfaces skip this test.
                        const bool behind[] = {false, light.position.y >= point.y, light.position.x < point.x,
                                              light.position.y < point.y, light.position.x >= point.x};
                        for (int face = 0; face < static_cast<int>(std::size(behind)); ++face)
                        {
                            auto &row = maps[static_cast<int>(LitSurface::TwoSided) + face][index];
                            row = std::min<int>(row, shade + (behind[face] ? 8 : 0));
                        }
                    }
                }
            }
        }
    }
    return true;
}

int Rampage::SceneLighting::spriteShade(Int2 position) const
{
    int shade = 12;
    for (const LevelLight &light : lights)
    {
        const int d = ArenaMathUtils::getApproximateEuclideanDistance(position, light.position);
        shade = std::min(shade, wallShade(d, light.radius));
    }
    return shade;
}
