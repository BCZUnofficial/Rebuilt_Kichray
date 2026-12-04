#pragma once
#include <cstdint>

// Layout of uint4[4], uint4[4], uint4 in the R4 WorldConstants cbuffer.
struct NativeHudRainSamples
{
    std::uint32_t mask[16], prefix[16], time[4];
};
static_assert(sizeof(NativeHudRainSamples) == 9 * 16, "HUD rain shader layout");

struct NativeHudRainHistory
{
    NativeHudRainSamples samples{};
    bool started = false;
    bool previous_open = false;

    // A bit represents actual rain reaching the camera at one 24 Hz tick.
    // A block prefix counts all exposed ticks strictly before that block.
    void Record(std::uint32_t tick, bool open, bool consecutive_frame)
    {
        const std::uint32_t last = samples.time[0];
        const bool fresh = !started || tick < last || tick - last >= 512;
        std::uint32_t first = tick;
        if (fresh)
        {
            samples = NativeHudRainSamples{};
            samples.time[2] = tick;
            started = true;
        }
        else if (tick == last)
        {
            previous_open = open;
            return;
        }
        else first = last + 1;

        // Interpolate short gaps only between consecutive, exposed frames.
        // At a doorway or after a stall, credit just the newly sampled tick.
        const bool fill = !fresh && consecutive_frame && tick - last <= 6 && previous_open && open;
        for (std::uint32_t step = 0; step <= tick - first; ++step)
        {
            const std::uint32_t sample = first + step;
            const std::uint32_t slot = (sample >> 5) & 15u;
            if ((sample & 31u) == 0u || (fresh && step == 0u))
            {
                samples.mask[slot] = 0;
                samples.prefix[slot] = samples.time[1];
            }
            if (fill || (sample == tick && open))
            {
                samples.mask[slot] |= 1u << (sample & 31u);
                ++samples.time[1];
            }
        }
        const std::uint32_t block = tick >> 5;
        const std::uint32_t oldest = block > 15 ? ((block - 15) << 5) : 0;
        if (oldest > samples.time[2]) samples.time[2] = oldest;
        samples.time[0] = tick;
        previous_open = open;
    }
};
