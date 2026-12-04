#pragma once
#include "NativeLensDrops.h"
#include <cstddef>
#include <cstdint>

namespace native_rain
{
// Two words per tile cover the independent rain and foot-splash budgets.
struct LensDropTiles
{
    static const unsigned Columns = 8, Rows = 6;
    LensDropSprite drops[LensDropCapacity];
    std::uint32_t masks[Columns * Rows][2];
    LensDropLight incident[LensDropCapacity];

    static unsigned Tile(float uv, unsigned divisions)
    {
        if (uv <= 0.f) return 0;
        if (uv >= 1.f) return divisions - 1;
        return static_cast<unsigned>(uv * divisions);
    }

    void Fill(const LensDropSprite* active, const LensDropLight* lights, unsigned count, unsigned width, unsigned height)
    {
        *this = LensDropTiles{};
        for (unsigned i = 0; i < count; ++i)
        {
            const LensDropSprite& drop = active[i];
            drops[i] = drop;
            incident[i] = lights[i];
            // Optical support, including the soft rim, fits inside 1.4 radii.
            const float ry = drop.radius * 1.4f;
            const float rx = ry * float(height) / float(width);
            const unsigned left = Tile(drop.x - rx, Columns), right = Tile(drop.x + rx, Columns);
            const unsigned top = Tile(drop.y - ry, Rows), bottom = Tile(drop.y + ry, Rows);
            for (unsigned y = top; y <= bottom; ++y)
                for (unsigned x = left; x <= right; ++x)
                    masks[y * Columns + x][i >> 5] |= std::uint32_t(1) << (i & 31);
        }
    }
};
static_assert(LensDropCapacity == 56 && offsetof(LensDropTiles, incident) == 1280
    && sizeof(LensDropTiles) == 2176, "final PS lens constants");
}
