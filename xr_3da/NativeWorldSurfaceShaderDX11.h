#pragma once
namespace native_world_shader
{
inline std::string ScreenVertex(const NativeWorldProgramDescDX11&,const NativeWorldVertexLayoutDX11& layout)
{
    std::ostringstream s;s<<"#define NATIVE_INPUT_FIELDS ";
    bool transformed=false;
    for(unsigned i=0;i<layout.element_count;++i){const auto& e=layout.elements[i];unsigned n=Components(e.type);
        s<<Scalar(e.type)<<(n==1?"":std::to_string(n))<<" a"<<i<<":"<<Semantic(e.semantic)<<unsigned(e.semantic_index)<<"; ";
        transformed|=e.semantic==NativeWorldSemanticDX11::PositionT;
    }
    s<<"\n#define NATIVE_INPUT_ASSIGNMENTS ";
    for(unsigned i=0;i<layout.element_count;++i){const auto& e=layout.elements[i];using S=NativeWorldSemanticDX11;
        if(e.semantic_index==0&&(e.semantic==S::Position||e.semantic==S::PositionT))s<<"p="<<InputValue(e,i)<<";";
        if(e.semantic_index==0&&e.semantic==S::Color)s<<"o.c="<<InputValue(e,i)<<";";
        if(e.semantic_index==0&&e.semantic==S::Texcoord)s<<"o.tc=("<<InputValue(e,i)<<").xy;";
        if(e.semantic_index==1&&e.semantic==S::Color)s<<"o.fog=("<<InputValue(e,i)<<").a;";
    }
    if(transformed)s<<"\n#define NATIVE_TRANSFORMED";
    return s.str()+"\n#include \"native/screen.vs\"\n";
}
inline std::string ScreenPixel(const NativeWorldProgramDescDX11& d)
{
    std::string s=AlphaDefines(d);using E=NativeWorldScreenEquationDX11;
    if(d.screen==E::Wallmark)s+="#define NATIVE_WALLMARK\n";
    else if(d.screen==E::Modulate2X)s+="#define NATIVE_MODULATE 2\n";
    else if(d.screen==E::Modulate4X)s+="#define NATIVE_MODULATE 4\n";
    if(d.fog)s+="#define NATIVE_FOG\n";
    return s+"#include \"native/screen.ps\"\n";
}
inline std::string SurfacePixel(const NativeWorldProgramDescDX11& d)
{
    const std::string name=d.pixel_shader;std::string code=PixelDefines(d);
    if(name=="model_env_lq")code+="#define NATIVE_ENV\n";
    if(name=="lmapE")code+="#define NATIVE_LMAP\n";
    if(name=="accum_emissive"||name=="accum_emissivel")code+="#define NATIVE_EMISSIVE\n";
    if(name=="simple_color")code+="#define NATIVE_PORTAL\n";
    if(name=="simple")code+="#define NATIVE_SIMPLE\n";
    if(d.fog&&(name=="model_def_lq"||name=="lmapE"))code+="#define NATIVE_SURFACE_FOG\n";
    return code+"#include \"programs/"+name+".ps\"\n";
}
}
