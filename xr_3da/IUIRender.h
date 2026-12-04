#pragma once

// UI owns layout and batching. The selected backend owns these opaque resources.
class IUIRender;
struct UIShaderResource;
struct UIGeometryResource;
struct UITextureResource;
enum UIGeometryKind { UITextureVertices, UIColorVertices, UITextureQuadVertices };

struct UIColorVertex
{
    Fvector4 p;
    u32 color;
    IC void set(const UIColorVertex& src) { *this=src; }
    IC void set(float x, float y, u32 c) { set(x,y,.0001f,.9999f,c); }
    IC void set(int x, int y, u32 c) { set(float(x),float(y),.0001f,.9999f,c); }
    IC void set(float x, float y, float z, float w, u32 c) { p.set(x,y,z,w); color=c; }
};

struct UIVertex
{
    Fvector4 p;
    u32 color;
    Fvector2 uv;
    IC void set(const UIVertex& src) { *this = src; }
    IC void set(float x, float y, u32 c, Fvector2& t) { set(x,y,.0001f,.9999f,c,t.x,t.y); }
    IC void set(float x, float y, u32 c, float u, float v) { set(x,y,.0001f,.9999f,c,u,v); }
    IC void set(int x, int y, u32 c, float u, float v) { set(float(x),float(y),.0001f,.9999f,c,u,v); }
    IC void set(float x, float y, float z, float w, u32 c, float u, float v)
    { p.set(x,y,z,w); color=c; uv.x=u; uv.y=v; }
    IC void transform(const Fvector& v, const Fmatrix& matSet)
    {
        p.w =   matSet._14*v.x + matSet._24*v.y + matSet._34*v.z + matSet._44;
        p.x =  (matSet._11*v.x + matSet._21*v.y + matSet._31*v.z + matSet._41)/p.w;
        p.y = -(matSet._12*v.x + matSet._22*v.y + matSet._32*v.z + matSet._42)/p.w;
        p.z =  (matSet._13*v.x + matSet._23*v.y + matSet._33*v.z + matSet._43)/p.w;
    }
};

class ENGINE_API UIShader
{
    friend class IUIRender;
    IUIRender* owner;
    UIShaderResource* resource;
public:
    UIShader(int null_value = 0);
    UIShader(const UIShader& rhs);
    ~UIShader();
    UIShader& operator=(const UIShader& rhs);
    UIShader& operator=(int null_value);
    operator bool() const { return resource != 0; }
    bool operator!() const { return resource == 0; }
    void create(LPCSTR shader, LPCSTR textures = 0, LPCSTR constants = 0, LPCSTR matrices = 0);
    void destroy();
};

class ENGINE_API UIGeometry
{
    friend class IUIRender;
    IUIRender* owner;
    UIGeometryResource* resource;
public:
    UIGeometry(int null_value = 0);
    UIGeometry(const UIGeometry& rhs);
    ~UIGeometry();
    UIGeometry& operator=(const UIGeometry& rhs);
    UIGeometry& operator=(int null_value);
    operator bool() const { return resource != 0; }
    bool operator!() const { return resource == 0; }
    void create(UIGeometryKind kind = UITextureVertices);
    void destroy();
    u32 stride() const;
};

// A borrowed texture preserves the tutorial's original non-owning CTexture*.
class ENGINE_API UITextureView
{
    friend class IUIRender;
    friend class UITexture;
protected:
    IUIRender* owner;
    UITextureResource* resource;
    UITextureView(IUIRender& service, UITextureResource* value);
public:
    UITextureView(int null_value = 0);
    UITextureView& operator=(int null_value);
    operator bool() const { return resource != 0; }
    bool operator!() const { return resource == 0; }
    UITextureView* operator->() { return this; }
    const UITextureView* operator->() const { return this; }
    u32 get_Width() const;
    u32 get_Height() const;
    void video_Sync(u32 time) const;
    void video_Play(BOOL looped, u32 time = 0xFFFFFFFF) const;
    void video_Pause(BOOL state) const;
    void video_Stop() const;
    BOOL video_IsPlaying() const;
};

// The standalone video player retains its active texture, as ref_texture did.
class ENGINE_API UITexture : public UITextureView
{
    void Assign(const UITextureView& rhs);
public:
    UITexture(int null_value = 0);
    UITexture(const UITexture& rhs);
    UITexture(const UITextureView& rhs);
    ~UITexture();
    UITexture& operator=(const UITexture& rhs);
    UITexture& operator=(const UITextureView& rhs);
    UITexture& operator=(int null_value);
    void destroy();
};

class ENGINE_API IUIRender
{
    friend class UIShader;
    friend class UIGeometry;
    friend class UITextureView;
    friend class UITexture;
protected:
    virtual UIShaderResource* CreateShader(LPCSTR shader, LPCSTR textures, LPCSTR constants, LPCSTR matrices) = 0;
    virtual void RetainShader(UIShaderResource*) = 0;
    virtual void ReleaseShader(UIShaderResource*) = 0;
    virtual UIGeometryResource* CreateGeometry(UIGeometryKind kind) = 0;
    virtual void RetainGeometry(UIGeometryResource*) = 0;
    virtual void ReleaseGeometry(UIGeometryResource*) = 0;
    virtual u32 GeometryStride(UIGeometryResource*) const = 0;
    virtual void RetainTexture(UITextureResource*) = 0;
    virtual void ReleaseTexture(UITextureResource*) = 0;
    virtual u32 TextureWidth(UITextureResource*) = 0;
    virtual u32 TextureHeight(UITextureResource*) = 0;
    virtual void VideoSync(UITextureResource*, u32 time) = 0;
    virtual void VideoPlay(UITextureResource*, BOOL looped, u32 time) = 0;
    virtual void VideoPause(UITextureResource*, BOOL state) = 0;
    virtual void VideoStop(UITextureResource*) = 0;
    virtual BOOL VideoIsPlaying(UITextureResource*) = 0;
    virtual UITextureResource* ActiveTexture(u32 stage) = 0;
    virtual void BindShader(UIShaderResource*) = 0;
    virtual void BindGeometry(UIGeometryResource*) = 0;
public:
    enum Primitive { TriangleList, TriangleFan, LineStrip, LineList };
    virtual ~IUIRender() {}
    void SetShader(const UIShader& shader) { BindShader(shader.resource); }
    void SetGeometry(const UIGeometry& geometry) { BindGeometry(geometry.resource); }
    UITextureView GetActiveTexture(u32 stage) { return UITextureView(*this, ActiveTexture(stage)); }
    virtual void SetAlphaRef(u32 value) = 0;
    virtual void SetScissor(Irect* rect) = 0;
    virtual UIVertex* LockVertices(u32 count, u32 stride, u32& offset) = 0;
    virtual UIColorVertex* LockColorVertices(u32 count, u32 stride, u32& offset) = 0;
    virtual void UnlockVertices(u32 count, u32 stride) = 0;
    virtual void Draw(Primitive type, u32 offset, u32 primitive_count) = 0;
    virtual void DrawIndexed(Primitive type, u32 offset, u32 start_vertex, u32 vertex_count, u32 start_index, u32 primitive_count) = 0;
    virtual bool SupportsMovieShader() const = 0;
};

// Selection is stable while any UI resource remains alive.
ENGINE_API IUIRender& GetUIRender();
