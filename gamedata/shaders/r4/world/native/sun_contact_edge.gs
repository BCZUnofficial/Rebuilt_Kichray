struct Vertex {
    float4 position : SV_Position;
    noperspective float3 bary : TEXCOORD0;
};

// Preserve the depth rasterization of the original triangle. Barycentrics
// give the pixel shader the three *geometric* lines in shadow-texel units.
[maxvertexcount(3)]
void main(triangle float4 clip[3] : SV_Position, inout TriangleStream<Vertex> stream)
{
    [unroll] for (uint i = 0; i < 3; ++i) {
        Vertex v;
        v.position = clip[i];
        v.bary = float3(i == 0, i == 1, i == 2);
        stream.Append(v);
    }
}
