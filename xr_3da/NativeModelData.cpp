#include "NativeCPUAllocation.h"
#include "NativeModelData.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace native_model
{
namespace
{
constexpr std::uint32_t Skin1 = 0x12071980, Skin2 = Skin1 * 2;
struct Failure : std::runtime_error { using std::runtime_error::runtime_error; };
void Require(bool condition, const char* text) { if (!condition) throw Failure(text); }
struct Reader
{
    Bytes bytes;
    std::size_t position = 0;
    explicit Reader(Bytes b) : bytes(b) { Require(b.data || !b.size, "null input bytes"); }
    std::size_t Left() const { return bytes.size - position; }
    Bytes Take(std::size_t n)
    {
        Require(n <= Left(), "truncated source data");
        Bytes b{bytes.data ? bytes.data + position : nullptr, n}; position += n; return b;
    }
    template<class T> T Read() { T result; const Bytes b = Take(sizeof(T)); std::memcpy(&result, b.data, sizeof(T)); return result; }
    std::string String()
    {
        const std::size_t begin = position;
        while (position < bytes.size && bytes.data[position]) ++position;
        Require(position < bytes.size, "unterminated source string");
        std::string s(reinterpret_cast<const char*>(bytes.data + begin), position - begin); ++position; return s;
    }
};
std::vector<std::uint8_t> Copy(Bytes b) { return b.size ? std::vector<std::uint8_t>(b.data, b.data + b.size) : std::vector<std::uint8_t>(); }
struct Chunks
{
    Bytes source;
    const DecodeOptions& options;
    std::vector<std::shared_ptr<std::vector<std::uint8_t>>> decompressed;
    Chunks(Bytes bytes, const DecodeOptions& o) : source(bytes), options(o) {}
    bool Find(std::uint32_t id, Bytes& output)
    {
        Reader r(source);
        while (r.Left() >= 8)
        {
            const auto tag=r.Read<std::uint32_t>(), declared=r.Read<std::uint32_t>();
            const bool compressed=(tag&0x80000000u)!=0;
            if ((tag&0x7fffffffu)!=id)
            {
                // IReader::find_chunk only inspects the requested chunk. An
                // unrelated trailer is not a reason to reject earlier data.
                if(declared>r.Left()) return false;
                r.Take(declared);continue;
            }
            // IReader::open_chunk treats a zero-size chunk as absent.
            if (!declared) return false;
            if(declared>r.Left())
            {
                // Two real SoC OGF files overstate the final motion-reference
                // string chunk by four bytes. Release reads only r_stringZ;
                // require that exact read to fit, never fabricate missing data.
                Require(id==19 && !compressed,"truncated requested source chunk");
                Reader text({source.data+r.position,r.Left()});text.String();
                output=r.Take(r.Left());
            }
            else output=r.Take(declared);
            if (compressed)
            {
                Require(options.decompress_chunk != nullptr, "compressed chunk requires VFS LZHUF callback");
                auto storage = std::make_shared<std::vector<std::uint8_t>>();
                Require(options.decompress_chunk(output, *storage, options.decompress_context), "chunk decompression failed");
                decompressed.push_back(storage); output = {storage->data(), storage->size()};
            }
            return true;
        }
        return false;
    }
    Bytes Need(std::uint32_t id) { Bytes b; Require(Find(id, b), "required source chunk absent"); return b; }
};
std::uint32_t ElementSize(VertexType t)
{
    static const std::uint8_t sizes[] = {4,8,12,16,4,4,4,8,4,4,8,4,8,4,4,4,8};
    const auto n = static_cast<unsigned>(t); Require(n < sizeof(sizes), "unsupported vertex declaration type"); return sizes[n];
}
void ReadDeclaration(Reader& r, VertexBuffer& vb)
{
    for (unsigned n = 0; n <= 64; ++n)
    {
        VertexElement e = r.Read<VertexElement>();
        if (e.stream == 0xff && static_cast<unsigned>(e.type) == 17) return;
        Require(n < 64, "vertex declaration lacks END");
        Require(static_cast<unsigned>(e.semantic) <= 13, "unsupported vertex declaration semantic");
        const auto size = ElementSize(e.type);
        vb.declaration.push_back(e);
        if (e.stream == 0) vb.stride = std::max(vb.stride, static_cast<std::uint32_t>(e.offset) + size);
    }
}
void FVF(std::uint32_t fvf, std::vector<VertexElement>& elements, std::uint32_t& stride)
{
    stride = 0;
    auto add = [&](VertexType type, Semantic usage, std::uint8_t index = 0)
    {
        elements.push_back({0,static_cast<std::uint16_t>(stride),type,0,usage,index}); stride += ElementSize(type);
    };
    const auto position = fvf & 0x400e;
    if (position == 2) add(VertexType::Float3, Semantic::Position);
    else if (position == 4) add(VertexType::Float4, Semantic::PositionT);
    else if (position == 0x4002) add(VertexType::Float4, Semantic::Position);
    else if (position >= 6 && position <= 14)
    {
        add(VertexType::Float3, Semantic::Position);
        unsigned weights = (position - 4) / 2;
        const auto indices = fvf & (0x1000 | 0x8000);
        if (indices) --weights;
        Require(weights <= 4, "invalid FVF blend weight count");
        if (weights) add(static_cast<VertexType>(weights - 1), Semantic::BlendWeight);
        if (indices) add((indices & 0x1000) ? VertexType::UByte4 : VertexType::ColorBGRA8, Semantic::BlendIndices);
    }
    else throw Failure("unsupported FVF position format");
    if (fvf & 0x10) add(VertexType::Float3, Semantic::Normal);
    if (fvf & 0x20) add(VertexType::Float1, Semantic::PointSize);
    if (fvf & 0x40) add(VertexType::ColorBGRA8, Semantic::Color);
    if (fvf & 0x80) add(VertexType::ColorBGRA8, Semantic::Color, 1);
    const auto textures = (fvf >> 8) & 15;
    Require(textures <= 8, "invalid FVF texture count");
    static const VertexType dims[] = {VertexType::Float2,VertexType::Float3,VertexType::Float4,VertexType::Float1};
    for (unsigned n = 0; n < textures; ++n) add(dims[(fvf >> (16 + n * 2)) & 3], Semantic::Texcoord, static_cast<std::uint8_t>(n));
}
std::shared_ptr<SlideWindows> ReadSlides(Bytes b)
{
    Reader r(b); auto slides = std::make_shared<SlideWindows>();
    for (auto& v : slides->reserved) v = r.Read<std::uint32_t>();
    const auto count = r.Read<std::uint32_t>(); Require(count <= r.Left()/sizeof(SlideWindow), "truncated slide windows");
    slides->windows.resize(count);
    const auto raw = r.Take(count * sizeof(SlideWindow));
    if (raw.size) std::memcpy(slides->windows.data(),raw.data,raw.size);
    return slides;
}
template<class T> const std::shared_ptr<const T>& Get(const std::vector<std::shared_ptr<const T>>& items, std::uint32_t id)
{ Require(id < items.size(), "geometry container ID out of range"); return items[id]; }
void VertexRef(Reader& r, const GeometryBank* bank, Mesh& mesh)
{
    Require(bank != nullptr, "vertex container requires geometry bank");
    mesh.vertices = Get(bank->vertices, r.Read<std::uint32_t>());
    mesh.first_vertex = r.Read<std::uint32_t>(); mesh.vertex_count = r.Read<std::uint32_t>();
}
void IndexRef(Reader& r, const GeometryBank* bank, Mesh& mesh)
{
    Require(bank != nullptr, "index container requires geometry bank");
    mesh.indices = Get(bank->indices, r.Read<std::uint32_t>());
    mesh.first_index = r.Read<std::uint32_t>(); mesh.index_count = r.Read<std::uint32_t>(); mesh.primitive_count = mesh.index_count / 3;
}
void ValidateMesh(const Mesh& m, bool skin)
{
    Require(m.indices && std::uint64_t(m.first_index)+m.index_count <= m.indices->indices.size(), "index range outside source buffer");
    if (!skin) Require(m.vertices && std::uint64_t(m.first_vertex)+m.vertex_count <= m.vertices->count, "vertex range outside source buffer");
}
void ReadMesh(Chunks& chunks, const GeometryBank* bank, Mesh& mesh, bool skin)
{
    Bytes b;
    if (chunks.Find(21,b)) { Reader r(b); VertexRef(r,bank,mesh); IndexRef(r,bank,mesh); }
    else
    {
        if (!skin)
        {
            if (chunks.Find(7,b)) { Reader r(b); VertexRef(r,bank,mesh); }
            else
            {
                Reader r(chunks.Need(3)); auto vb = std::make_shared<VertexBuffer>();
                FVF(r.Read<std::uint32_t>(),vb->declaration,vb->stride); vb->count = r.Read<std::uint32_t>();
                Require(vb->count <= r.Left()/vb->stride, "truncated FVF vertex buffer"); vb->bytes = Copy(r.Take(std::size_t(vb->count)*vb->stride));
                mesh.vertex_count = vb->count; mesh.vertices = vb;
            }
        }
        if (chunks.Find(8,b)) { Reader r(b); IndexRef(r,bank,mesh); }
        else
        {
            Reader r(chunks.Need(4)); auto ib = std::make_shared<IndexBuffer>(); const auto count = r.Read<std::uint32_t>();
            Require(count <= r.Left()/2, "truncated index buffer"); ib->indices.resize(count);
            const auto raw = r.Take(std::size_t(count)*2); if (raw.size) std::memcpy(ib->indices.data(),raw.data,raw.size);
            mesh.indices = ib; mesh.index_count = count; mesh.primitive_count = count/3;
        }
    }
    ValidateMesh(mesh,skin);
}
void ReadSkin(Bytes b, SkinData& skin, const DecodeOptions& options)
{
    Reader r(b); skin.format = r.Read<std::uint32_t>(); skin.count = r.Read<std::uint32_t>();
    Require(skin.format == Skin1 || skin.format == Skin2, "unsupported source skinned vertex format");
    const auto stride = skin.format == Skin1 ? 60u : 64u; Require(skin.count <= r.Left()/stride, "truncated skinned vertices");
    skin.source_vertices = Copy(r.Take(std::size_t(skin.count)*stride));
    std::vector<std::uint16_t> bones; std::uint16_t maximum = 0;
    auto bone = [&](std::uint16_t id) { maximum = std::max(maximum,id); if (std::find(bones.begin(),bones.end(),id)==bones.end()) bones.push_back(id); };
    for (std::uint32_t i=0;i<skin.count;++i)
    {
        Reader v({skin.source_vertices.data()+std::size_t(i)*stride,stride});
        if (skin.format == Skin1) { v.Take(56); bone(static_cast<std::uint16_t>(v.Read<std::uint32_t>())); }
        else { bone(v.Read<std::uint16_t>()); bone(v.Read<std::uint16_t>()); }
    }
    if (skin.format == Skin1 && !options.editor && bones.size()==1) { skin.mode=SkinMode::Single; skin.single_bone=bones[0]; }
    else if (!(options.editor && skin.format==Skin1) && maximum <= (options.editor?0:options.hardware_bones))
    { skin.mode=skin.format==Skin1?SkinMode::OneBone:SkinMode::TwoBones; skin.bone_count=static_cast<std::uint16_t>(maximum+1); }
    if (bones.size() > (options.editor?0u:1u)) skin.bones_used=std::move(bones);
}
Float3 Sub(Float3 a,Float3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
Float3 Normal(Float3 a, bool safe)
{
    float q=a.x*a.x+a.y*a.y+a.z*a.z;
    if (!safe || q>std::numeric_limits<float>::min()) { q=std::sqrt(1.f/q); a.x*=q; a.y*=q; a.z*=q; } return a;
}
Float3 Triangle(Float3 a,Float3 b,Float3 c)
{
    a=Sub(b,a); b=Sub(c,b); return Normal({a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x},true);
}
void ReadLod(Bytes bytes,VisualData& v)
{
    Reader r(bytes);
    for (auto& f:v.facets)
    {
        for(auto& vertex:f.vertices) vertex=r.Read<LodVertex>();
        Float3 n{};
        for(unsigned k=0;k<4;++k) { const auto t=Triangle(f.vertices[k].position,f.vertices[(k+1)%4].position,f.vertices[(k+2)%4].position); n.x+=t.x;n.y+=t.y;n.z+=t.z; }
        n.x/=4.f;n.y/=4.f;n.z/=4.f; n=Normal(n,false); f.normal={-n.x,-n.y,-n.z};
    }
    float s[]={ (v.bounds.maximum.x-v.bounds.minimum.x)*.5f,(v.bounds.maximum.y-v.bounds.minimum.y)*.5f,(v.bounds.maximum.z-v.bounds.minimum.z)*.5f };
    std::sort(s,s+3); const float radius=v.bounds.radius, a=s[1];
    const float sf=4.f*(.5f*(radius*radius*std::asin(a/radius)+a*std::sqrt(radius*radius-a*a)));
    const float ss=3.14159265358979323846f*radius*radius; v.lod_factor=sf/ss;
}
void ReadVisual(Bytes bytes,const GeometryBank* normal,const GeometryBank* alternative,VisualData& v,const DecodeOptions& o,unsigned depth)
{
    Require(depth<256,"OGF hierarchy recursion exceeds limit"); Chunks chunks(bytes,o); Reader h(chunks.Need(1));
    Require(h.Left()==44,"invalid OGF header size"); Require(h.Read<std::uint8_t>()==4,"unsupported OGF version");
    v.type=h.Read<std::uint8_t>(); v.material_id=h.Read<std::uint16_t>();
    v.bounds.minimum=h.Read<Float3>();v.bounds.maximum=h.Read<Float3>();v.bounds.center=h.Read<Float3>();v.bounds.radius=h.Read<float>();
    Bytes b;
    if(chunks.Find(2,b)) { Reader r(b);v.texture_override=true;v.texture=r.String();v.shader=r.String(); }
    const bool skinned=v.type==4 || v.type==5;
    if(v.type==0 || v.type==2 || skinned || v.type==7 || v.type==11)
    {
        ReadMesh(chunks,normal,v.mesh,skinned);v.has_mesh=true;
        if(skinned)
        {
            ReadSkin(chunks.Need(3),v.skin,o);v.mesh.first_vertex=0;v.mesh.vertex_count=v.skin.count;
            if(v.skin.mode!=SkinMode::Software) { auto vb=std::make_shared<VertexBuffer>();std::string error;Require(PackHardwareSkin(v.skin,*vb,error),error.c_str());v.mesh.vertices=vb; }
        }
        if(chunks.Find(22,b))
        {
            Chunks fast(b,o);Reader r(fast.Need(21));VertexRef(r,alternative,v.fast_mesh);IndexRef(r,alternative,v.fast_mesh);
            // Fvisual::Load uses the normal iCount here, even for the fast mesh.
            v.fast_mesh.primitive_count=v.mesh.index_count/3;ValidateMesh(v.fast_mesh,false);v.has_fast_mesh=true;
            if(v.type==2 || v.type==4) v.fast_slides=ReadSlides(fast.Need(6));
        }
        if(v.type==2 || v.type==4) v.slides=ReadSlides(chunks.Need(6));
        if(v.type==7 || v.type==11)
        {
            Reader r(chunks.Need(12));for(auto& f:v.tree.transform)f=r.Read<float>();
            for(auto& f:v.tree.scale)f=r.Read<float>()*.5f;for(auto& f:v.tree.bias)f=r.Read<float>()*.5f;
            if(v.type==11) { Reader s(chunks.Need(20));Require(normal!=nullptr,"tree slide container requires geometry bank");v.slides=Get(normal->slide_windows,s.Read<std::uint32_t>()); }
        }
    }
    else if(v.type==1 || v.type==3 || v.type==6 || v.type==10)
    {
        if(chunks.Find(10,b))
        {
            Reader r(b);const auto count=r.Read<std::uint32_t>();Require(count<=r.Left()/4,"truncated child IDs");v.linked_children=true;v.child_ids.reserve(count);
            for(std::uint32_t i=0;i<count;++i)v.child_ids.push_back(r.Read<std::uint32_t>());
        }
        else
        {
            Chunks children(chunks.Need(9),o);
            for(std::uint32_t id=0;children.Find(id,b);++id) { v.children.emplace_back();ReadVisual(b,normal,alternative,v.children.back(),o,depth+1); }
        }
        if(v.type==6) ReadLod(chunks.Need(11),v);
        if(v.type==3 || v.type==10)
        {
            // Kinematics reads bones and motions from the original IReader. Keep
            // validation of all previously checked chunks, including compressed
            // mod assets, but release each temporary as soon as it is inspected.
            bool has_bone_names = false;
            for (const auto id : {13u,14u,15u,16u,17u,18u,19u,23u})
            {
                Chunks metadata(bytes, o);
                Bytes chunk;
                if (!metadata.Find(id, chunk)) continue;
                if (id == 13) has_bone_names = true;
                if (id == 23 && chunk.size) {
                    std::size_t n = 0;
                    while (n < chunk.size && chunk.data[n] != '\r' && chunk.data[n] != '\n' && chunk.data[n] != 0) ++n;
                    v.skeleton_lod.assign(reinterpret_cast<const char*>(chunk.data), n);
                }
            }
            Require(has_bone_names, "skeleton bone names absent");
        }
    }
    else throw Failure("OGF visual type is not a geometry/hierarchy/skeleton type");
}
template<class F> bool Try(F&& f,std::string& error)
{
    try { f();error.clear();return true; }
    catch(const std::exception& e) { error=e.what();return false; }
}
template<class T> void Append(std::vector<std::uint8_t>& bytes,const T& value)
{ const auto old=bytes.size();bytes.resize(old+sizeof(T));std::memcpy(bytes.data()+old,&value,sizeof(T)); }
int Quantize(float value,float multiplier,float bias,int lo,int hi)
{ const float n=std::floor(value*multiplier+bias);return n<lo?lo:n>hi?hi:static_cast<int>(n); }
std::uint32_t PackedNormal(Float3 n,std::uint8_t a)
{
    n=Normal(n,true);
    auto q=[](float v){return Quantize(v+1.f,127.5f,0.f,0,255);};
    return (std::uint32_t(a)<<24)|(std::uint32_t(q(n.x))<<16)|(std::uint32_t(q(n.y))<<8)|std::uint32_t(q(n.z));
}
}
static_assert(sizeof(VertexElement)==8,"source declaration ABI");
static_assert(sizeof(SlideWindow)==8,"source slide window ABI");
static_assert(sizeof(LodVertex)==28,"source LOD vertex ABI");

bool DecodeFVF(std::uint32_t fvf,std::vector<VertexElement>& elements,std::uint32_t& stride,std::string& error)
{ return Try([&]{std::vector<VertexElement> e;std::uint32_t s;FVF(fvf,e,s);elements=std::move(e);stride=s;},error); }
bool DecodeGeometry(Bytes bytes,GeometryBank& output,std::string& error,const DecodeOptions& o)
{
    return Try([&]
    {
        GeometryBank bank;Chunks chunks(bytes,o);Reader v(chunks.Need(9));const auto vc=v.Read<std::uint32_t>();
        Require(vc<=v.Left()/12,"invalid vertex buffer count");bank.vertices.reserve(vc);
        for(std::uint32_t i=0;i<vc;++i)
        {
            auto vb=std::make_shared<VertexBuffer>();ReadDeclaration(v,*vb);Require(vb->stride!=0,"vertex stream zero has zero stride");
            vb->count=v.Read<std::uint32_t>();Require(vb->count<=v.Left()/vb->stride,"truncated geometry vertex buffer");
            vb->bytes=Copy(v.Take(std::size_t(vb->count)*vb->stride));bank.vertices.push_back(vb);
        }
        Reader r(chunks.Need(10));const auto ic=r.Read<std::uint32_t>();Require(ic<=r.Left()/4,"invalid index buffer count");bank.indices.reserve(ic);
        for(std::uint32_t i=0;i<ic;++i)
        {
            auto ib=std::make_shared<IndexBuffer>();const auto count=r.Read<std::uint32_t>();Require(count<=r.Left()/2,"truncated geometry index buffer");
            ib->indices.resize(count);const auto raw=r.Take(std::size_t(count)*2);if(raw.size)std::memcpy(ib->indices.data(),raw.data,raw.size);bank.indices.push_back(ib);
        }
        Bytes b;if(chunks.Find(11,b))
        {
            Reader s(b);const auto count=s.Read<std::uint32_t>();Require(count<=s.Left()/20,"invalid slide container count");
            for(std::uint32_t i=0;i<count;++i)
            {
                const auto start=s.position;s.Take(16);const auto n=s.Read<std::uint32_t>();Require(n<=s.Left()/8,"truncated slide container");s.Take(std::size_t(n)*8);
                bank.slide_windows.push_back(ReadSlides({b.data+start,s.position-start}));
            }
        }
        output=std::move(bank);
    },error);
}
bool DecodeVisual(Bytes b,const GeometryBank* n,const GeometryBank* a,VisualData& output,std::string& error,const DecodeOptions& o)
{ return Try([&]{VisualData v;ReadVisual(b,n,a,v,o,0);output=std::move(v);},error); }
bool DecodeLevelMaterials(Bytes b,std::vector<MaterialName>& output,std::string& error,const DecodeOptions& o)
{
    return Try([&]
    {
        std::vector<MaterialName> materials;Chunks chunks(b,o);Reader r(chunks.Need(2));const auto count=r.Read<std::uint32_t>();Require(count<=r.Left(),"invalid material count");materials.reserve(count);
        for(std::uint32_t i=0;i<count;++i)
        {
            MaterialName m;m.encoded=r.String();if(!m.encoded.empty()) {const auto slash=m.encoded.find('/');Require(slash!=std::string::npos,"level material lacks shader/texture delimiter");m.shader=m.encoded.substr(0,slash);m.textures=m.encoded.substr(slash+1);}materials.push_back(std::move(m));
        }
        output=std::move(materials);
    },error);
}
bool DecodeLevel(Bytes b,const GeometryBank& n,const GeometryBank& a,LevelData& output,std::string& error,const DecodeOptions& o)
{
    return Try([&]
    {
        LevelData level;Chunks chunks(b,o);std::string material_error;
        Require(DecodeLevelMaterials(b,level.materials,material_error,o),material_error.c_str());
        Chunks visuals(chunks.Need(3),o);Bytes raw;
        for(std::uint32_t id=0;visuals.Find(id,raw);++id) {level.visuals.emplace_back();ReadVisual(raw,&n,&a,level.visuals.back(),o,0);}
        for(const auto& v:level.visuals) {Require(v.material_id<level.materials.size(),"visual material ID outside level table");for(auto id:v.child_ids)Require(id<level.visuals.size(),"visual child ID outside level table");}
        output=std::move(level);
    },error);
}
bool PackHardwareSkin(const SkinData& skin,VertexBuffer& output,std::string& error)
{
    return Try([&]
    {
        Require(skin.mode!=SkinMode::Software,"software skin requires current CPU pose");const bool two=skin.format==Skin2;
        Require(two || skin.format==Skin1,"unsupported skin format");const auto source_stride=two?64u:60u;
        Require(std::uint64_t(skin.count)*source_stride==skin.source_vertices.size(),"invalid skin source byte count");
        VertexBuffer vb;vb.count=skin.count;vb.stride=two?28:24;vb.bytes.reserve(std::size_t(vb.count)*vb.stride);
        vb.declaration={{0,0,VertexType::Short4,0,Semantic::Position,0},{0,8,VertexType::ColorBGRA8,0,Semantic::Normal,0},{0,12,VertexType::ColorBGRA8,0,Semantic::Tangent,0},{0,16,VertexType::ColorBGRA8,0,Semantic::Binormal,0},{0,20,two?VertexType::Short4:VertexType::Short2,0,Semantic::Texcoord,0}};
        for(std::uint32_t i=0;i<skin.count;++i)
        {
            Reader r({skin.source_vertices.data()+std::size_t(i)*source_stride,source_stride});std::uint32_t b0=0,b1=0;
            if(two){b0=r.Read<std::uint16_t>();b1=r.Read<std::uint16_t>();}
            const auto p=r.Read<Float3>(),n=r.Read<Float3>(),t=r.Read<Float3>(),b=r.Read<Float3>();
            const float weight=two?r.Read<float>():0.f;const float u=r.Read<float>(),v=r.Read<float>();if(!two)b0=r.Read<std::uint32_t>();
            for(float f:{p.x,p.y,p.z})Append(vb.bytes,static_cast<std::int16_t>(Quantize(f,32767.f/12.f,0,-32768,32767)));
            Append(vb.bytes,static_cast<std::int16_t>(two?1:Quantize(1,32767.f/12.f,0,-32768,32767)));
            Append(vb.bytes,PackedNormal(n,static_cast<std::uint8_t>(two?Quantize(weight,255.f,.5f,0,255):b0*3)));
            Append(vb.bytes,PackedNormal(t,0));Append(vb.bytes,PackedNormal(b,0));
            Append(vb.bytes,static_cast<std::int16_t>(Quantize(u,32767.f/16.f,0,-32768,32767)));Append(vb.bytes,static_cast<std::int16_t>(Quantize(v,32767.f/16.f,0,-32768,32767)));
            if(two){Append(vb.bytes,static_cast<std::int16_t>(b0*3));Append(vb.bytes,static_cast<std::int16_t>(b1*3));}
        }
        output=std::move(vb);
    },error);
}
}
