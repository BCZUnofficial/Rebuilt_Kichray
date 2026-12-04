#pragma once

#include <cmath>
#include <cstdint>

namespace native_water
{
    struct TransportClock
    {
        std::uint64_t elapsed_ms = 0;
        std::uint32_t last_ms = 0;

        std::uint64_t Read(std::uint32_t now_ms)
        {
            elapsed_ms += std::uint32_t(now_ms - last_ms);
            last_ms = now_ms;
            return elapsed_ms;
        }
    };

    struct RippleTravel
    {
        float vertical, horizontal;
    };

    inline float TileTravel(std::uint64_t elapsed_ms, std::uint64_t period_ms, double speed_variation)
    {
        constexpr double tau = 6.283185307179586;
        const double u = double(elapsed_ms % period_ms) / double(period_ms);
        // Integrating the speed keeps both travel and velocity continuous at the tile seam.
        return float(u + speed_variation / tau * std::sin(tau * u));
    }

    inline RippleTravel CausticTravel(std::uint64_t elapsed_ms, std::uint64_t source_period_ms)
    {
        if (!source_period_ms)
            return {};
        return {TileTravel(elapsed_ms, 8 * source_period_ms, 0.025),
                TileTravel(elapsed_ms, 10 * source_period_ms, -0.030)};
    }
}
