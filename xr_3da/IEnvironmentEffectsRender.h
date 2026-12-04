#ifndef XR_ENVIRONMENT_EFFECTS_RENDER_H
#define XR_ENVIRONMENT_EFFECTS_RENDER_H
#pragma once

class IReader;

// CPU-produced effect vertices. No graphics API formats or handles cross this boundary.
#pragma pack(push,4)
struct EnvironmentEffectVertex
{
    Fvector p;
    u32 color;
    Fvector2 t;
    void set(float x, float y, float z, u32 c, float u, float v)
    { p.set(x,y,z); color=c; t.set(u,v); }
    void set(const Fvector& position, u32 c, float u, float v)
    { p.set(position); color=c; t.set(u,v); }
};
// World-space contact. Age is seconds since the collision; the seed is
// stable for the lifetime of this impact and shared by all its parts.
struct RainImpactInstance
{
    Fvector position;
    float age;
    Fvector normal;
    float seed;
};
static_assert(sizeof(RainImpactInstance) == 32, "rain impact instance layout");
#pragma pack(pop)

class IEffectShader
{
public:
    virtual ~IEffectShader() {}
    virtual void AddRef() = 0;
    virtual void Release() = 0;
    virtual bool IsValid() const = 0;
};

// Like the original ref_shader, copies share a resource and never allocate.
// The constructor adopts the factory's initial reference.
class EffectShaderRef
{
    IEffectShader* value;
public:
    EffectShaderRef() : value(0) {}
    explicit EffectShaderRef(IEffectShader* shader) : value(shader) {}
    EffectShaderRef(const EffectShaderRef& other) : value(other.value)
    { if (value) value->AddRef(); }
    ~EffectShaderRef() { destroy(); }
    EffectShaderRef& operator=(const EffectShaderRef& other)
    {
        IEffectShader* replacement=other.value;
        if (replacement) replacement->AddRef();
        destroy();
        value=replacement;
        return *this;
    }
    void destroy() { if (value) { value->Release(); value=0; } }
    operator bool() const { return value && value->IsValid(); }
    IEffectShader* get() const { return value; }
};

// Retains the original member destruction position, including rain's GPU refs
// being released after the CPU containers. Each implementation frees itself.
template <class T> class EffectRenderOwner
{
    T* value;
    EffectRenderOwner(const EffectRenderOwner&);
    EffectRenderOwner& operator=(const EffectRenderOwner&);
public:
    EffectRenderOwner() : value(0) {}
    ~EffectRenderOwner() { reset(); }
    void reset(T* replacement=0)
    {
        if (value!=replacement) { if (value) value->Release(); value=replacement; }
    }
    T* operator->() const { return value; }
    T* get() const { return value; }
};

class IRainRender
{
public:
    virtual ~IRainRender() {}
    virtual void Release() = 0;
    virtual void Initialize(IReader* model) = 0;
    virtual void DestroyDropModel() = 0;
    virtual const Fsphere& DropBounds() const = 0;
    virtual EnvironmentEffectVertex* BeginRain(u32 vertexCount) = 0;
    virtual void EndRain(u32 vertexCount) = 0;
    virtual void BeginDrops(u32 capacity) = 0;
    virtual void TransferDrop(Fmatrix& transform, u32 color, u32 index) = 0;
    // Flush relocks immediately, including an eventual empty final batch.
    virtual void FlushDrops() = 0;
    virtual void EndDrops(u32 count) = 0;
    virtual bool DetailedImpacts() const { return false; }
    virtual void SubmitImpacts(const RainImpactInstance*, u32, u32) {}
};

class ILensFlareRender
{
public:
    virtual ~ILensFlareRender() {}
    virtual void Release() = 0;
    virtual void CreateGeometry() = 0;
    virtual void DestroyGeometry() = 0;
    virtual EnvironmentEffectVertex* Begin(u32 maximumFlares) = 0;
    virtual void End(const EffectShaderRef* shaders, u32 count) = 0;
};

class IThunderboltModel
{
public:
    virtual ~IThunderboltModel() {}
    virtual void Release() = 0;
};

class IThunderboltRender
{
public:
    virtual ~IThunderboltRender() {}
    virtual void Release() = 0;
    virtual void CreateGeometry() = 0;
    virtual void DestroyGeometry() = 0;
    virtual void RenderModel(IThunderboltModel& model, Fmatrix& transform, float dv) = 0;
    virtual EnvironmentEffectVertex* BeginGradients() = 0;
    virtual void EndGradients(const EffectShaderRef& top, const EffectShaderRef& center) = 0;
};

#endif
