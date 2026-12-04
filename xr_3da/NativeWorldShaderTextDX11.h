#pragma once
#include "NativeWorldGeometryDX11.h"
#include <string>
#include <sstream>

// CPU specialization is limited to program/options and the input declaration.
// Shader expressions and entry bodies are external assets under shaders/r4.
namespace native_world_shader
{
inline const char* Prelude() { return "#include \"native/world_prelude.hlsli\"\n"; }
inline std::string AlphaDefines(const NativeWorldProgramDescDX11& d)
{
    if(!d.state.alpha_test)return {};
    return "#define NATIVE_ALPHA_TEST\n#define NATIVE_ALPHA_REFERENCE "+std::to_string(d.state.alpha_reference)+
        ".0\n#define NATIVE_ALPHA_FUNCTION "+std::to_string(d.state.alpha_function)+"\n";
}
inline std::string PixelDefines(const NativeWorldProgramDescDX11& d)
{
    std::string code=AlphaDefines(d);
    if(d.static_sun)code+="#define USE_R2_STATIC_SUN\n";
    if(d.fog)code+="#define NATIVE_FOG\n";
    return code;
}
inline unsigned Components(NativeWorldVertexTypeDX11 t)
{
    using T = NativeWorldVertexTypeDX11;
    switch (t) {
    case T::Float1: return 1;
    case T::Float2: case T::Short2: case T::Short2N: case T::UShort2N: case T::Half2: return 2;
    case T::Float3: return 3;
    case T::UDec3: case T::Dec3N: return 1; // One packed uint, decoded in the input wrapper.
    default: return 4;
    }
}
inline const char* Scalar(NativeWorldVertexTypeDX11 t)
{
    using T = NativeWorldVertexTypeDX11;
    if (t == T::Short2 || t == T::Short4) return "int";
    if (t == T::UByte4 || t == T::UDec3 || t == T::Dec3N) return "uint";
    return "float";
}
inline const char* Semantic(NativeWorldSemanticDX11 s)
{
    static const char* names[] = {"POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD",
        "TANGENT", "BINORMAL", "TESSFACTOR", "POSITIONT", "COLOR", "FOG", "DEPTH", "SAMPLE"};
    const unsigned index = static_cast<unsigned>(s);
    return index < sizeof(names)/sizeof(names[0]) ? names[index] : nullptr;
}
// Select the declaration's unpack macro; arithmetic lives in input_values.hlsli.
inline std::string InputValue(const NativeWorldVertexElementDX11& e, unsigned index)
{
    using T = NativeWorldVertexTypeDX11;
    const char* macro=e.type==T::ColorBGRA8?"NATIVE_COLOR":e.type==T::UDec3?"NATIVE_UDEC3":
        e.type==T::Dec3N?"NATIVE_DEC3N":nullptr;
    const std::string name=macro?macro:"NATIVE_FLOAT"+std::to_string(Components(e.type));
    return name+"(input.a"+std::to_string(index)+")";
}
inline bool IsParticlePixel(const std::string& name)
{return name=="base_lplanes"||name=="particle"||name=="particle2t"||name=="particle_alphaonly"||name=="particle_distort"||name.compare(0,11,"particle_s-")==0;}
inline bool IsSurfaceVertex(const std::string& name)
{return name=="model_def_lplanes"||name.compare(0,13,"model_distort")==0||name=="particle"||name=="particle-clip"||name=="model_def_lq"||name=="model_env_lq"||name=="vert"||name=="lmapE"||name=="portal"||name=="wmark";}
inline bool IsSurfacePixel(const std::string& name)
{return name=="model_def_lq"||name=="model_env_lq"||name=="vert"||name=="lmapE"||name=="simple_color"||name=="accum_emissive"||name=="accum_emissivel"||name=="simple";}
inline std::string WaterPixel(const NativeWorldProgramDescDX11& d);
inline std::string SurfacePixel(const NativeWorldProgramDescDX11& d);
inline std::string ParticlePixel(const NativeWorldProgramDescDX11& d);
inline std::string ScreenVertex(const NativeWorldProgramDescDX11&,const NativeWorldVertexLayoutDX11&);
inline std::string ScreenPixel(const NativeWorldProgramDescDX11&);
inline std::string Vertex(const NativeWorldProgramDescDX11& d, const NativeWorldVertexLayoutDX11& layout)
{
    if(d.screen!=NativeWorldScreenEquationDX11::None)return ScreenVertex(d,layout);
    const std::string name = d.vertex_shader;
    const bool shadow=name.find("shadow_direct_")==0;
    const bool model = name.find("deffer_model_") == 0||name.find("shadow_direct_model")==0||name.find("model_")==0;
    const bool tree = name.find("deffer_tree_") == 0||name.find("shadow_direct_tree")==0;
    const bool shadow_base=shadow&&!model&&!tree&&name=="shadow_direct_base";
    const bool shadow_aref=shadow&&(tree||name.find("aref")!=std::string::npos);
    const bool deferred_particle = name == "deffer_particle";
    const bool particle = deferred_particle||name=="particle"||name=="particle-clip";
    const bool lod = name == "lod";
    const bool water = name == "water" || name == "waterd";
    const bool bump = name.find("bump") != std::string::npos || name == "deffer_impl_flat_d";
    const char* output = name=="dumb"?"v2p":shadow?(shadow_aref?"v_shadow_direct_aref":"v_shadow_direct"):IsSurfaceVertex(name)||lod||water ? "vf" : particle ? "p_particle" : (bump ? "p_bumped" : "p_flat");
    std::string input_type = name=="dumb"?"float4":(name=="portal"||water)?"v_vert":shadow_base?"a2v":lod ? "vv" : tree ? "v_tree" : (particle ? "vv" : "v_static");
    if (model) input_type = d.skin == NativeWorldSkinDX11::Software ? "v_model" : "v_model_skinned_" + std::to_string(static_cast<int>(d.skin));
    std::ostringstream code;
    if (d.static_sun) code << "#define USE_R2_STATIC_SUN\n";
    if (shadow&&d.hardware_shadow) code << "#define USE_HWSMAP\n";
    if (model) code << "#define SKIN_" << (d.skin==NativeWorldSkinDX11::Software?"NONE":std::to_string(static_cast<int>(d.skin))) << "\n";
    code << "#define NATIVE_INPUT_TYPE " << input_type << "\n#define NATIVE_OUTPUT_TYPE " << output << "\n";
    if (name=="water") code << "#define NATIVE_WATER_COLOR\n";
    if (deferred_particle) code << "#define NATIVE_DEFERRED_PARTICLE\n";
    code << "#define NATIVE_INPUT_FIELDS ";
    for (unsigned i = 0; i < layout.element_count; ++i) {
        const auto& e = layout.elements[i];
        const unsigned n = Components(e.type);
        code << Scalar(e.type) << (n == 1 ? "" : std::to_string(n)) << " a" << i << ':' << Semantic(e.semantic) << unsigned(e.semantic_index) << "; ";
    }
    code << "\n#define NATIVE_INPUT_ASSIGNMENTS ";
    for (unsigned i = 0; i < layout.element_count; ++i) {
        const auto& e = layout.elements[i];
        const char* field = nullptr;
        unsigned n = 4;
        using S = NativeWorldSemanticDX11;
        if(name=="dumb"){
            if(e.semantic_index==0&&e.semantic==S::Position)code<<"v="<<InputValue(e,i)<<"; ";
            continue;
        }
        if(name=="portal"){
            if(e.semantic_index==0&&e.semantic==S::Position)code<<"v.pos="<<InputValue(e,i)<<"; ";
            if(e.semantic_index==0&&e.semantic==S::Color)code<<"v.color="<<InputValue(e,i)<<"; ";
            continue;
        }
        if(water){
            if(e.semantic_index==0)switch(e.semantic){
            case S::Position:field="P";break;
            case S::Normal:field="N";break;
            case S::Tangent:field="T";break;
            case S::Binormal:field="B";break;
            case S::Color:field="color";break;
            case S::Texcoord:field="uv";n=2;break;
            default:break;
            }
            if(field)code<<"v."<<field<<"=("<<InputValue(e,i)<<")."<<(n==2?"xy":"xyzw")<<"; ";
            continue;
        }
        if(shadow_base){if(e.semantic_index==0&&e.semantic==S::Position)code<<"v.P="<<InputValue(e,i)<<"; ";
            else if(e.semantic_index==0&&e.semantic==S::Texcoord)code<<"v.tc0="<<InputValue(e,i)<<"; ";continue;}
        if (lod) {
            if (e.semantic==S::Position&&e.semantic_index<2) { field=e.semantic_index?"pos1":"pos0"; n=3; }
            if (e.semantic==S::Normal&&e.semantic_index<2) { field=e.semantic_index?"n1":"n0"; n=3; }
            if (e.semantic==S::Color&&e.semantic_index==0) field="sun_af";
            if (e.semantic==S::Texcoord&&e.semantic_index<4) {
                static const char* fields[]={"tc0","tc1","rgbh0","rgbh1"}; field=fields[e.semantic_index]; n=e.semantic_index<2?2:4;
            }
            if (field) code << "v." << field << "=(" << InputValue(e,i) << ")." << (n==2?"xy":n==3?"xyz":"xyzw") << "; ";
            continue;
        }
        if (e.semantic_index == 0) switch (e.semantic) {
        case S::Position: field="P"; break;
        case S::Normal: if (!particle) { field=model?"N":"Nh"; n=model&&d.skin!=NativeWorldSkinDX11::OneBone&&d.skin!=NativeWorldSkinDX11::TwoBones?3:4; } break;
        case S::Tangent: if (!particle) { field="T"; n=model||tree?3:4; } break;
        case S::Binormal: if (!particle) { field="B"; n=model||tree?3:4; } break;
        case S::Texcoord: field="tc"; n=tree||(model&&d.skin==NativeWorldSkinDX11::TwoBones)?4:2; break;
        case S::Color: if (!model&&!tree) field=particle?"c":"color"; break;
        default: break;
        }
        if (e.semantic == S::Texcoord && e.semantic_index == 1 && !model && !tree && !particle) { field="lmh"; n=2; }
        if (field) code << "v." << field << "=(" << InputValue(e,i) << ")." << (n==2?"xy":n==3?"xyz":"xyzw") << "; ";
    }
    code << "\n#include \"programs/" << name << ".vs\"\n";
    return code.str();
}
inline std::string Pixel(const NativeWorldProgramDescDX11& d)
{
    if(d.screen!=NativeWorldScreenEquationDX11::None)return ScreenPixel(d);
    const std::string name=d.pixel_shader;
    if(name=="water"||name=="waterd")return WaterPixel(d);
    if(IsParticlePixel(name))return ParticlePixel(d);
    if(IsSurfacePixel(name))return SurfacePixel(d);
    std::string code=PixelDefines(d);
    if(name=="dumb"||name.find("shadow_direct_")==0){
        if(d.hardware_shadow)code+="#define USE_HWSMAP\n";
        if(name=="dumb")code+="#define NATIVE_DUMB\n";
        const char* type=name.find("aref")!=std::string::npos?"v_shadow_direct_aref":"v_shadow_direct";
        return code+"#define NATIVE_PIXEL_TYPE "+type+"\n#include \"programs/"+name+".ps\"\n";
    }
    const char* type=name=="lod"?"vf":name=="deffer_particle"?"p_particle":
        (name.find("bump")!=std::string::npos||name=="deffer_impl_flat_d")?"p_bumped":"p_flat";
    return code+"#define main SourcePS\n#define NATIVE_PIXEL_TYPE "+type+"\n#include \"programs/"+name+".ps\"\n";
}
}
#include "NativeWorldSurfaceShaderDX11.h"
#include "NativeWorldParticleShaderDX11.h"
#include "NativeWorldWaterShaderDX11.h"
