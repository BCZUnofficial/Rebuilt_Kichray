#pragma once

struct ID3D11ShaderResourceView;

// Borrowed for a draw. The level owns both immutable buffers, including when
// the rain effect is disabled. Cell extents are in world XZ, heights in metres.
struct NativeLevelWaterViewDX11
{
    ID3D11ShaderResourceView* lookup=nullptr;
    ID3D11ShaderResourceView* triangles=nullptr;
    float x=0, z=0, inverse_cell=0, min_y=0, max_y=0;
    unsigned width=0, height=0;
};
