#pragma once
#include <cstdint>

namespace native_source_bc
{
struct Pixel { float r,g,b,a; };
// kind is 1,2,3 for BC1/BC2/BC3. Exactly sixteen pixels per block.
void Decode(unsigned kind, const unsigned char* block, Pixel* pixels);
void Encode(unsigned kind, const Pixel* pixels, bool dither, unsigned char* block);
}
