#pragma once
#include "NativeModelData.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace native_rain
{
struct WaterTriangle {
    native_model::Float3 p[3]; float transmission=1.f;
    float uv[3][2]={};
    std::uint32_t basis[3][2]={}; // packed tangent and binormal in source D3DCOLOR order
    float detail=0;              // largest base-UV stretch per world metre, zero without a known normal map
};

inline void AppendWaterMesh(const native_model::VisualData& visual, std::vector<WaterTriangle>& water,
                            float transmission=1.f, bool usesWaterNormal=true)
{
    const auto& mesh = visual.mesh;
    if (!mesh.vertices || !mesh.indices) return;
    const auto& vb = *mesh.vertices;
    const auto pos = std::find_if(vb.declaration.begin(), vb.declaration.end(),
        [](const native_model::VertexElement& e) {
            return !e.stream && !e.index && e.semantic == native_model::Semantic::Position &&
                (e.type == native_model::VertexType::Float3 || e.type == native_model::VertexType::Float4);
        });
    if (pos == vb.declaration.end() || pos->offset + sizeof(native_model::Float3) > vb.stride ||
        vb.count > vb.bytes.size() / vb.stride || mesh.first_vertex > vb.count ||
        mesh.vertex_count > vb.count - mesh.first_vertex ||
        mesh.first_index > mesh.indices->indices.size() ||
        mesh.index_count > mesh.indices->indices.size() - mesh.first_index) return;
    using S=native_model::Semantic;
    using T=native_model::VertexType;
    const native_model::VertexElement *tc=nullptr,*tan=nullptr,*bin=nullptr;
    for (const auto& e : vb.declaration) {
        if (e.stream || e.index || e.offset+4u>vb.stride) continue;
        if (e.semantic==S::Texcoord &&
            (e.type==T::Short2 || e.type==T::Short4 ||
             ((e.type==T::Float2 || e.type==T::Float3 || e.type==T::Float4) && e.offset+8u<=vb.stride))) tc=&e;
        if (e.type==T::ColorBGRA8) {
            if (e.semantic==S::Tangent) tan=&e;
            if (e.semantic==S::Binormal) bin=&e;
        }
    }
    const bool chart=usesWaterNormal && tc && tan && bin;
    auto start = mesh.first_index, count = mesh.primitive_count * 3;
    if (visual.slides && !visual.slides->windows.empty()) {
        const auto& full = visual.slides->windows.front();
        if (full.offset > mesh.index_count || 3u * full.triangles > mesh.index_count - full.offset) return;
        start += full.offset;
        count = full.triangles * 3u;
    }
    for (unsigned i = 0; i + 2 < count; i += 3) {
        WaterTriangle tri;
        tri.transmission=transmission;
        bool valid = true;
        for (unsigned j = 0; j < 3; ++j) {
            const auto index = mesh.indices->indices[start + i + j];
            if (index >= mesh.vertex_count) { valid = false; break; }
            const auto vertex = std::size_t(mesh.first_vertex) + index;
            const auto* bytes=vb.bytes.data() + vertex * vb.stride;
            std::memcpy(&tri.p[j],bytes+pos->offset,sizeof(tri.p[j]));
            const auto& p = tri.p[j];
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) { valid = false; break; }
            if (chart) {
                std::memcpy(&tri.basis[j][0],bytes+tan->offset,4);
                std::memcpy(&tri.basis[j][1],bytes+bin->offset,4);
                if(tc->type==T::Short2 || tc->type==T::Short4) {
                    std::int16_t raw[2]; std::memcpy(raw,bytes+tc->offset,4);
                    tri.uv[j][0]=float(raw[0]); tri.uv[j][1]=float(raw[1]);
                } else std::memcpy(tri.uv[j],bytes+tc->offset,8);
                for(unsigned k=0;k<2;++k)
                    tri.uv[j][k]=(tri.uv[j][k]+float(tri.basis[j][k]>>24)/255.f)/1024.f;
            }
        }
        if (!valid) continue;
        const auto& a = tri.p[0]; const auto& b = tri.p[1]; const auto& c = tri.p[2];
        const float determinant=(b.x-a.x)*(c.z-a.z) - (c.x-a.x)*(b.z-a.z);
        if (std::abs(determinant)<=1e-8f)continue;
        if(chart){
            float sx=0, sz=0;
            for(unsigned k=0;k<2;++k){
                const float ab=tri.uv[1][k]-tri.uv[0][k], ac=tri.uv[2][k]-tri.uv[0][k];
                const float dx=(ab*(c.z-a.z)-ac*(b.z-a.z))/determinant;
                const float dz=(ac*(b.x-a.x)-ab*(c.x-a.x))/determinant;
                sx+=dx*dx; sz+=dz*dz;
            }
            const float stretch=std::sqrt((std::max)(sx,sz));
            if(std::isfinite(stretch))tri.detail=stretch;
        }
        water.push_back(tri);
    }
}

// Cell ranges followed by triangle IDs. Cells only narrow the search. The
// actual shore and surface height come from the original three vertices.
struct WaterGrid
{
    float x = 0, z = 0, inverse_cell = 0;
    unsigned width = 0, height = 0;
    std::vector<unsigned> lookup;
    explicit WaterGrid(const std::vector<WaterTriangle>& tris)
    {
        if (tris.empty()) return;
        float right = x = tris.front().p[0].x, back = z = tris.front().p[0].z;
        for (const auto& tri : tris) for (const auto& p : tri.p) {
            x = (std::min)(x, p.x); z = (std::min)(z, p.z);
            right = (std::max)(right, p.x); back = (std::max)(back, p.z);
        }
        inverse_cell = 1.f / (std::max)(1.f, (std::max)(right-x, back-z) / 511.f);
        width = 1 + unsigned((right-x) * inverse_cell);
        height = 1 + unsigned((back-z) * inverse_cell);
        const unsigned cells = width * height;
        std::vector<unsigned> cursor(cells, 0);
        auto visit = [&](const WaterTriangle& t, const auto& write) {
            unsigned x0 = width-1, x1 = 0, z0 = height-1, z1 = 0;
            for (const auto& p : t.p) {
                const unsigned u = (std::min)(width-1, unsigned((p.x-x)*inverse_cell));
                const unsigned v = (std::min)(height-1, unsigned((p.z-z)*inverse_cell));
                x0 = (std::min)(x0,u); x1 = (std::max)(x1,u);
                z0 = (std::min)(z0,v); z1 = (std::max)(z1,v);
            }
            for (unsigned v=z0; v<=z1; ++v)
                for (unsigned u=x0; u<=x1; ++u) write(v*width+u);
        };
        for (const auto& t : tris) visit(t,[&](unsigned cell) { ++cursor[cell]; });
        lookup.resize(cells+1);
        lookup[0] = cells+1;
        for (unsigned i=0; i<cells; ++i) {
            lookup[i+1] = lookup[i]+cursor[i];
            cursor[i] = lookup[i];
        }
        lookup.resize(lookup.back());
        for (unsigned id=0; id<tris.size(); ++id)
            visit(tris[id],[&](unsigned cell) { lookup[cursor[cell]++] = id; });
    }
};
}
