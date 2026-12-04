#include "NativeTextureSourcePlan.h"

namespace native_texture_source
{
namespace
{
bool PowerOfTwo(std::uint32_t value)
{
    return value && !(value & (value - 1));
}
std::uint32_t Smaller(std::uint32_t a, std::uint32_t b)
{
    return a < b ? a : b;
}
std::uint32_t DefaultExtent(std::uint32_t value, std::uint32_t maximum)
{
    if (value >= maximum) return maximum;
    std::uint32_t result = 1;
    while (result < value) result <<= 1;
    return result;
}
std::uint32_t LevelCount(std::uint32_t width, std::uint32_t height)
{
    std::uint32_t value = width > height ? width : height;
    std::uint32_t count = 0;
    while (value) { ++count; value >>= 1; }
    return count;
}
}

bool Requirements(const Layout& requested, bool compressed,
    std::uint32_t max_width, std::uint32_t max_height, Layout& result)
{
    if (!requested.width || !requested.height || !PowerOfTwo(max_width) ||
        !PowerOfTwo(max_height) || (compressed && (max_width < 4 || max_height < 4))) return false;
    Layout out = requested;
    out.width = Smaller(out.width, max_width);
    out.height = Smaller(out.height, max_height);
    if (compressed)
    {
        // BC requirements round explicit dimensions to whole blocks. They do
        // not round them to powers of two (17 becomes 20, not 32).
        out.width = (out.width + 3u) & ~3u;
        out.height = (out.height + 3u) & ~3u;
    }
    const std::uint32_t maximum_mips = LevelCount(out.width, out.height);
    out.mips = out.mips ? Smaller(out.mips, maximum_mips) : maximum_mips;
    result = out;
    return true;
}

bool Build(const Input& input, const Limits& limits, Plan& result)
{
    if (!input.file.width || !input.file.height || !input.file.mips) return false;
    const std::uint32_t max_width = input.cube ? limits.cube : limits.width;
    const std::uint32_t max_height = input.cube ? limits.cube : limits.height;
    if (!PowerOfTwo(max_width) || !PowerOfTwo(max_height)) return false;
    if (input.cube && input.file.width != input.file.height) return false;
    Plan out = {};
    out.file = input.file;
    out.requested_skip = input.requested_skip;
    out.faces = input.cube ? 6u : 1u;
    out.uses_tw = !input.cube;
    Layout dimensions = { DefaultExtent(input.file.width, max_width),
        DefaultExtent(input.file.height, max_height), input.file.mips };
    if (!Requirements(dimensions, input.block_compressed, max_width, max_height, out.initial)) return false;
    out.requested = out.initial;
    if (out.uses_tw)
    {
        std::uint32_t skip = input.requested_skip;
        while (out.requested.mips > 1 && skip)
        {
            out.requested.width /= 2;
            out.requested.height /= 2;
            --out.requested.mips;
            --skip;
        }
        if (out.requested.width < 1) out.requested.width = 1;
        if (out.requested.height < 1) out.requested.height = 1;
        out.applied_skip = input.requested_skip - skip;
        if (!Requirements(out.requested, input.block_compressed, max_width, max_height, out.final)) return false;
    }
    else out.final = out.initial;
    result = out;
    return true;
}

bool Mip(const Layout& image, std::uint32_t index, Layout& result)
{
    if (index >= image.mips || !image.width || !image.height) return false;
    std::uint32_t width = image.width, height = image.height;
    for (std::uint32_t i = 0; i < index; ++i) { width /= 2; height /= 2; }
    result = { width ? width : 1, height ? height : 1, 1 };
    return true;
}

bool ReverseCopy(const Plan& plan, std::uint32_t iteration, Copy& result)
{
    if (!plan.uses_tw || iteration >= plan.final.mips || plan.final.mips > plan.initial.mips) return false;
    Copy out = {};
    out.source_mip = plan.initial.mips - 1 - iteration;
    out.destination_mip = plan.final.mips - 1 - iteration;
    if (!Mip(plan.initial, out.source_mip, out.source) || !Mip(plan.final, out.destination_mip, out.destination)) return false;
    result = out;
    return true;
}

std::uint32_t SourceMemoryBytes(std::uint32_t skip, std::uint32_t mips, std::uint32_t bytes)
{
    if (mips == 1) return bytes;
    float result = float(bytes);
    while (skip > 0) { --skip; result -= result / 1.333f; }
    // All defined source inputs are non-negative; truncation equals iFloor.
    return static_cast<std::uint32_t>(result);
}
}
