#pragma once

class IReader;
class INativeDetailRender;

// Engine CPU representation of the SoC .dm payload. No legacy shader, geometry
// or device object belongs to this model. The renderer owns its keyed material.
class NativeDetailModel
{
    INativeDetailRender& render_;
    int vertex_cache_;
public:
    struct fvfVertexIn { Fvector P;float u,v; };
    struct fvfVertexOut { Fvector P;u32 C;float u,v; };
    Fsphere bv_sphere;
    Fbox bv_bb;
    flags32 m_Flags;
    float m_fMinScale,m_fMaxScale;
    shared_str shader_name,texture_name;
    fvfVertexIn* vertices;
    u32 number_vertices;
    u16* indices;
    u32 number_indices;
    NativeDetailModel(INativeDetailRender* render,int vertex_cache);
    ~NativeDetailModel();
    void Load(IReader* reader);
    void Unload();
    void Optimize();
    void transfer(Fmatrix& transform,fvfVertexOut* vertices,u32 color,u16* indices,u32 offset);
    void transfer(Fmatrix& transform,fvfVertexOut* vertices,u32 color,u16* indices,u32 offset,float du,float dv);
private:
    NativeDetailModel(const NativeDetailModel&)=delete;
    NativeDetailModel& operator=(const NativeDetailModel&)=delete;
};
