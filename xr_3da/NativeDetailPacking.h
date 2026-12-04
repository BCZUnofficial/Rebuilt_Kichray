#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace native_detail_packing
{
struct Vertex {float x,y,z;std::int16_t u,v,t,padding;};
static_assert(sizeof(Vertex)==20,"source vertHW packing");
inline std::int16_t Quantize(float value,int(*floor)(float))
{
    int t=floor(value*float(16384));
    if(t<-32768)t=-32768;if(t>32767)t=32767;
    return std::int16_t(t&0xffff);
}
// Model is a typed neutral view. Source source-vertex bytes are copied, never
// reinterpreted as a foreign C++ object. No BB repair/centering/normalization.
template<class Model>
void Append(const Model& model,int(*floor)(float),
    std::vector<Vertex>& vertices,std::vector<std::uint16_t>& indices)
{
    for(std::uint32_t v=0;v<model.vertex_count;++v){
        float source[5];
        std::memcpy(source,static_cast<const unsigned char*>(model.vertices)+v*sizeof(source),sizeof(source));
        Vertex p;
        p.x=source[0];p.y=source[1];p.z=source[2];
        p.u=Quantize(source[3],floor);p.v=Quantize(source[4],floor);
        p.t=Quantize(source[1]/(model.maximum_y-model.minimum_y),floor);
        p.padding=0;
        vertices.push_back(p);
    }
    indices.insert(indices.end(),model.indices,model.indices+model.index_count);
}
}
