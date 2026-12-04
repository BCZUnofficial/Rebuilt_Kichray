#include "NativeCPUAllocation.h"
#include "NativeWorldMaterial.h"
#include "NativeResourceDataDX11.h"
#include <algorithm>
#include <cstring>
#include <limits>

namespace native_world_material
{
namespace
{
using native_resource_data::Read32;
struct Property { std::string name, text; std::uint32_t type=0,value=0; };
bool ReadProperties(const unsigned char* data,std::size_t size,std::vector<Property>& props,std::string& error)
{
    // Use the already validated native startup parser for format/bounds checks.
    native_resource_data::Material checked;
    if(!native_resource_data::ParseMaterial(data,size,checked,error))return false;
    std::size_t p=176;
    while(p<size) {
        Property v;v.type=Read32(data+p);p+=4;
        v.name=reinterpret_cast<const char*>(data+p);p+=v.name.size()+1;
        if(v.type==0)continue;
        v.value=Read32(data+p);
        std::size_t bytes=0;
        switch(v.type) {
        case 1:case 2:case 3:case 9:case 10:bytes=64;v.text=reinterpret_cast<const char*>(data+p);break;
        case 4:case 5:bytes=12;break;
        case 6:bytes=4;break;
        case 7:bytes=8+std::size_t(Read32(data+p+4))*68;break;
        default:error="unhandled source property";return false;
        }
        props.push_back(v);p+=bytes;
    }
    return true;
}
bool Prop(const std::vector<Property>& props,std::size_t i,std::uint32_t type,std::string& error)
{
    if(i<props.size()&&props[i].type==type)return true;
    error="unexpected source blender property layout";return false;
}
void PassBegin(Element& e,const std::string& vs,const std::string& ps,bool fog=false,
    bool ztest=true,bool zwrite=true,bool blend=false,Blend src=Blend::One,
    Blend dst=Blend::Zero,bool atest=false,std::uint32_t aref=0)
{
    Pass p;p.vertex_shader=vs;p.pixel_shader=ps;
    p.state.fog=fog;p.state.z_test=ztest;p.state.z_write=e.passes.empty()&&zwrite;
    p.state.blend=blend&&!(src==Blend::One&&dst==Blend::Zero);
    p.state.blend_source=p.state.blend?src:Blend::One;
    p.state.blend_destination=p.state.blend?dst:Blend::Zero;
    p.state.alpha_test=atest;p.state.alpha_ref=atest?std::min<std::uint32_t>(aref,255):0;
    e.passes.push_back(p);
}
void Sample(Element& e,const char* name,const std::string& texture,Address a=Address::Wrap,
    Filter mi=Filter::Linear,Filter mp=Filter::Linear,Filter ma=Filter::Linear)
{
    Sampler s;s.name=name;s.texture=texture;s.address=a;
    // Source r_Sampler's named filter promotion, not a blanket override.
    if((s.name=="s_base"||s.name=="s_detail")&&mi==Filter::Linear)mi=ma=Filter::Anisotropic;
    s.min_filter=mi;s.mip_filter=mp;s.mag_filter=ma;
    e.passes.back().samplers.push_back(s);
}
void Aniso(Element& e,const char* name,const std::string& tex)
{Sample(e,name,tex,Address::Wrap,Filter::Anisotropic,Filter::Linear,Filter::Anisotropic);}
void ClampLinear(Element& e,const char* name,const std::string& tex)
{Sample(e,name,tex,Address::Clamp,Filter::Linear,Filter::None,Filter::Linear);}
bool Detailed(Kind k)
{return k==Kind::Flat||k==Kind::LightmappedAref||k==Kind::VertexAref||k==Kind::Model||k==Kind::Terrain||k==Kind::Tree;}
void Uber(Element& e,const std::vector<std::string>& t,const TextureInfo& bump,const TextureInfo& detail,
    bool hq,const char* v,const char* p,bool aref,const std::string* detail_replace=0)
{
    // Literal SoC uber_deffer decisions, including lmap prefix and bumpX order.
    const bool lmap=t.size()>=3&&t[2].compare(0,4,"lmap")==0;
    const bool has_bump=!bump.bump.empty();
    std::string vs=std::string("deffer_")+v+(lmap?"_lmh":"");
    std::string ps=std::string("deffer_")+p+(lmap?"_lmh":"")+(aref?"_aref":"");
    vs+=has_bump?"_bump":"_flat";ps+=has_bump?"_bump":"_flat";
    if(hq&&(detail.detail_diffuse||detail.detail_bump)){vs+="_d";ps+="_d";}
    if(has_bump&&hq){vs+="-hq";ps+="-hq";}
    PassBegin(e,vs,ps);
    const std::string dt=detail_replace?*detail_replace:detail.detail;
    Aniso(e,"s_base",t[0]);Aniso(e,"s_bumpX",has_bump?bump.bump+"#":"");
    Aniso(e,"s_bump",bump.bump);Aniso(e,"s_bumpD",dt);Aniso(e,"s_detail",dt);
    if(lmap)ClampLinear(e,"s_hemi",t[2]);
}
void Shadow(Element& e,const std::vector<std::string>& t,const Options& o,const char* vs,bool aref)
{
    if(aref) {
        if(o.hardware_shadow)PassBegin(e,vs,"shadow_direct_base_aref",false,true,true,false,Blend::Zero,Blend::One,true,220);
        else PassBegin(e,vs,"shadow_direct_base_aref");
    } else PassBegin(e,vs,o.hardware_shadow?"dumb":"shadow_direct_base");
    Sample(e,"s_base",t[0]);
}
void Forward(Element& e,const char* vs,const char* ps,std::uint32_t ref)
{PassBegin(e,vs,ps,true,true,false,true,Blend::SourceAlpha,Blend::InverseSourceAlpha,true,ref);}
void Append32(std::string& s,std::uint32_t n)
{for(unsigned i=0;i<4;++i)s.push_back(char(n>>(8*i)));}
void AppendString(std::string& s,const std::string& v)
{Append32(s,static_cast<std::uint32_t>(v.size()));s+=v;}
}

bool DecodeDescription(const void* bytes,std::size_t size,Description& d,std::string& error)
{
    error.clear();if(!bytes||size<176){error="short source blender descriptor";return false;}
    const auto* b=static_cast<const unsigned char*>(bytes);std::vector<Property> p;
    if(!ReadProperties(b,size,p,error))return false;
    std::string cls(reinterpret_cast<const char*>(b),8);std::reverse(cls.begin(),cls.end());
    const unsigned version=b[172]|unsigned(b[173])<<8;
    d=Description();
    if(cls=="LM      "||cls=="V       ")d.kind=Kind::Flat;
    else if(cls=="LM_AREF ")d.kind=Kind::LightmappedAref;
    else if(cls=="V_AREF  ")d.kind=Kind::VertexAref;
    else if(cls=="MODEL   ")d.kind=Kind::Model;
    else if(cls=="LmBmmD  "||cls=="BmmDold ")d.kind=Kind::Terrain;
    else if(cls=="D_TREE  ")d.kind=Kind::Tree;
    else if(cls=="D_STILL ")d.kind=Kind::Detail;
    else if(cls=="MODELEbB")d.kind=Kind::EnvironmentModel;
    else if(cls=="LmEbB   ")d.kind=Kind::EnvironmentLightmapped;
    else if(cls=="S_SET   ")d.kind=Kind::ScreenSet;
    else if(cls=="PARTICLE")d.kind=Kind::Particle;
    else {error="world blender class not implemented: "+cls;return false;}
    if(!Prop(p,0,4,error)||!Prop(p,1,6,error)||!Prop(p,2,3,error)||!Prop(p,3,1,error))return false;
    d.priority=p[0].value;d.strict_sorting=p[1].value!=0;d.base_texture=p[2].text;d.base_matrix=p[3].text;
    switch(d.kind) {
    case Kind::Particle:
        if(!Prop(p,4,7,error)||!Prop(p,5,6,error)||!Prop(p,6,4,error))return false;
        d.particle_blend=p[4].value;d.particle_clamp=p[5].value!=0;d.alpha_ref=p[6].value;break;
    case Kind::ScreenSet: {
        if(!Prop(p,4,7,error))return false;
        d.screen_blend=p[4].value;std::size_t at=5;
        if(version!=2){if(!Prop(p,at,6,error))return false;d.screen_clamp=p[at++].value!=0;}
        if(!Prop(p,at,4,error))return false;d.alpha_ref=p[at++].value;
        bool* fields[]={&d.screen_ztest,&d.screen_zwrite,&d.screen_lighting,&d.screen_fog};
        for(bool* field:fields){if(!Prop(p,at,6,error))return false;*field=p[at++].value!=0;}
        break;}
    case Kind::LightmappedAref:case Kind::VertexAref:
        d.alpha_ref=200;
        if(version==1) {
            if(!Prop(p,4,4,error)||!Prop(p,5,6,error))return false;
            d.alpha_ref=p[4].value;d.alpha_blend=p[5].value!=0;
        }break;
    case Kind::Model:
        d.alpha_ref=32;
        if(version!=0) {
            if(!Prop(p,4,6,error)||!Prop(p,5,4,error))return false;
            d.alpha_blend=p[4].value!=0;d.alpha_ref=p[5].value;
        }break;
    case Kind::Terrain:
        if(!Prop(p,4,3,error)||!Prop(p,5,1,error))return false;
        d.second_texture=p[4].text;
        if(version>=3) {
            for(unsigned i=6;i<10;++i)if(!Prop(p,i,3,error))return false;
            d.terrain_r=p[6].text;d.terrain_g=p[7].text;d.terrain_b=p[8].text;d.terrain_a=p[9].text;
        }break;
    case Kind::Tree:
        if(!Prop(p,4,6,error))return false;
        d.alpha_blend=p[4].value!=0;
        if(version>=1){if(!Prop(p,5,6,error))return false;d.object_lod=p[5].value!=0;}break;
    case Kind::Detail:
        if(!Prop(p,4,6,error))return false;
        d.alpha_blend=p[4].value!=0;break;
    case Kind::EnvironmentModel:case Kind::EnvironmentLightmapped:
        if(!Prop(p,4,3,error)||!Prop(p,5,1,error))return false;
        d.second_texture=p[4].text;
        if(version>=1){if(!Prop(p,6,6,error))return false;d.alpha_blend=p[6].value!=0;}break;
    default:break;
    }
    return true;
}

bool Compile(const Description& d,const std::vector<std::string>& t,const TextureLookup& lookup,
             const Options& o,Material& out,std::string& error)
{
    out=Material();error.clear();
    if(t.empty()){error="source world material requires a base texture";return false;}
    if(d.strict_sorting&&d.priority/2!=1&&d.kind!=Kind::EnvironmentLightmapped){error="source strict sorting requires priority group 1";return false;}
    if((d.kind==Kind::Terrain&&t.size()<2)||
       ((d.kind==Kind::EnvironmentLightmapped||(d.kind==Kind::LightmappedAref&&d.alpha_blend))&&t.size()<3))
    {error="not enough source material textures";return false;}
    const TextureInfo bump=lookup.Describe(native_resource_data::TextureName(t[0]));
    for(unsigned i=0;i<6;++i) {
        Element& e=out.elements[i];
        // LmEbB's R2 Compile intentionally never invokes IBlender::Compile.
        if(d.kind!=Kind::EnvironmentLightmapped){e.priority=d.priority;e.strict_sorting=d.strict_sorting;}
        TextureInfo dt;
        // ResourceManager::_cpp_Create sets bDetail for 0/1/4, then
        // CBlender_Compile::_cpp_Compile resolves the blender's base property.
        if(Detailed(d.kind)&&((i<2&&!lookup.Describe(t[0]).detail.empty())||i==4)) {
            std::string name=d.base_texture;
            if(name.size()==6&&name.compare(0,5,"$base")==0&&name[5]>='0'&&name[5]<='7') {
                const unsigned index=unsigned(name[5]-'0');
                if(index>=t.size()){error="source detail base texture is out of range";return false;}
                name=t[index];
            }
            TextureInfo desc=lookup.Describe(name);
            if(!desc.detail.empty()){dt=desc;e.detail_scale=desc.detail_scale;e.detail_identity=name;}
        }
        const bool hq=i==0;
        switch(d.kind) {
        case Kind::Particle: {
            const unsigned mode=d.particle_blend;
            if(mode>5){error="source particle blend selector has no authored pass";return false;}
            if(i>2)break;
            if(i<2){
                if(mode==0)PassBegin(e,"deffer_particle","deffer_particle",false,true,true,false,Blend::One,Blend::Zero,false,200);
                else {const Blend src=mode==1||mode==5?Blend::SourceAlpha:mode==3||mode==4?Blend::DestinationColor:Blend::One;
                    const Blend dst=mode==1?Blend::InverseSourceAlpha:mode==3?Blend::Zero:mode==4?Blend::SourceColor:Blend::One;
                    PassBegin(e,"particle","particle",false,true,false,true,src,dst,true,0);}
            }else if(mode==0)PassBegin(e,"particle","particle",false,true,true,false,Blend::One,Blend::Zero,true,200);
            else{const char* shaders[]={"","particle_s-blend","particle_s-add","particle_s-mul","particle_s-mul","particle_s-aadd"};
                PassBegin(e,"particle-clip",shaders[mode],false,true,false,true,Blend::DestinationColor,Blend::Zero,true,0);}
            Sample(e,"s_base",t[0],d.particle_clamp?Address::Clamp:Address::Wrap);break;}
        case Kind::ScreenSet: {
            if(d.screen_blend>9){error="source screen blend selector has no authored state";return false;}
            const unsigned mode=d.screen_blend;
            const bool alpha=mode==1||mode==5||mode>=7;
            Blend src=Blend::One,dst=Blend::Zero;
            if(mode==1||mode==8||mode==9){src=Blend::SourceAlpha;dst=Blend::InverseSourceAlpha;}
            if(mode==2)dst=Blend::One;
            if(mode==3)src=Blend::DestinationColor;
            if(mode==4||mode==6){src=Blend::DestinationColor;dst=Blend::SourceColor;}
            if(mode==5){src=Blend::SourceAlpha;dst=Blend::One;}
            PassBegin(e,"null","null",d.screen_fog,d.screen_ztest,d.screen_zwrite,mode!=0,src,dst,alpha,mode==7?0:d.alpha_ref);
            Pass& pass=e.passes.back();pass.state.lighting=d.screen_lighting;
            pass.screen=mode==6?Pass::ScreenEquation::Wallmark:mode==9?Pass::ScreenEquation::Modulate4X:
                (mode==7||mode==8)?Pass::ScreenEquation::Modulate2X:Pass::ScreenEquation::Modulate;
            pass.screen_matrix=mode==6?"$null":d.base_matrix;
            std::string tex=d.base_texture;
            if(tex.size()==6&&tex.compare(0,5,"$base")==0&&tex[5]>='0'&&tex[5]<='7') {
                const unsigned index=unsigned(tex[5]-'0');
                if(index>=t.size()){error="source screen base texture is out of range";return false;}
                tex=t[index];
            }
            Sampler sampler;sampler.name="s_base";sampler.texture=tex;
            sampler.address=d.screen_clamp?Address::Clamp:Address::Wrap;
            pass.samplers.push_back(sampler); // Stage_Texture keeps LINEAR.
            if(mode==6){sampler.name="screen_unused1";sampler.texture="$null";pass.samplers.push_back(sampler);}
            break;}
        case Kind::Flat:
            if(i<2)Uber(e,t,bump,dt,hq,"base","base",false);
            else if(i==2)Shadow(e,t,o,"shadow_direct_base",false);break;
        case Kind::LightmappedAref:case Kind::VertexAref:
            if(d.alpha_blend) {
                if(i<2) {
                    const bool lm=d.kind==Kind::LightmappedAref;
                    Forward(e,lm?"lmapE":"vert",lm?"lmapE":"vert",d.alpha_ref);Sample(e,"s_base",t[0]);
                    if(lm){Sample(e,"s_lmap",t[1]);ClampLinear(e,"s_hemi",t[2]);Sample(e,"s_env","$user$env_s0",Address::Clamp);}
                }
            } else {
                e.priority=1;e.strict_sorting=false;
                if(i<2)Uber(e,t,bump,dt,hq,"base","base",true);
                else if(i==2)Shadow(e,t,o,"shadow_direct_base_aref",true);
            }break;
        case Kind::Model:
            if((d.alpha_blend&&d.alpha_ref<16)||d.strict_sorting) {
                if(i<2){Forward(e,"model_def_lq","model_def_lq",d.alpha_ref);Sample(e,"s_base",t[0]);}
            } else {
                if(i<2)Uber(e,t,bump,dt,hq,"model","base",d.alpha_blend);
                else if(i==2)Shadow(e,t,o,d.alpha_blend?"shadow_direct_model_aref":"shadow_direct_model",d.alpha_blend);
            }break;
        case Kind::Tree:
            if(i<2)Uber(e,t,bump,dt,hq,d.object_lod?"tree_s":"tree","base",d.alpha_blend);
            else if(i==2) {
                const char* vs=d.object_lod?"shadow_direct_tree_s":"shadow_direct_tree";
                if(d.alpha_blend)PassBegin(e,vs,"shadow_direct_base_aref",false,true,true,true,Blend::Zero,Blend::One,true,200);
                else PassBegin(e,vs,"shadow_direct_base");
                Sample(e,"s_base",t[0]);
            }break;
        case Kind::Detail:
            if(i<2)Uber(e,t,bump,dt,false,hq?"detail_w":"detail_s","base",true);break;
        case Kind::Terrain:
            if(i<2) {
                Uber(e,t,bump,dt,hq,hq?"impl":"base","impl",false,d.second_texture.empty()?0:&d.second_texture);
                if(hq)Sample(e,"s_mask",t[0]+"_mask");
                Sample(e,"s_lmap",t[1]);
                if(hq) {
                    Aniso(e,"s_dt_r",d.terrain_r);Aniso(e,"s_dt_g",d.terrain_g);
                    Aniso(e,"s_dt_b",d.terrain_b);Aniso(e,"s_dt_a",d.terrain_a);
                    Sample(e,"s_dn_r",d.terrain_r+"_bump");Sample(e,"s_dn_g",d.terrain_g+"_bump");
                    Sample(e,"s_dn_b",d.terrain_b+"_bump");Sample(e,"s_dn_a",d.terrain_a+"_bump");
                }
            }else if(i==2)Shadow(e,t,o,"shadow_direct_base",false);break;
        case Kind::EnvironmentModel:
            if(d.alpha_blend) {
                if(i<2){Forward(e,"model_env_lq","model_env_lq",0);Sample(e,"s_base",t[0]);Sample(e,"s_env",d.second_texture,Address::Clamp);}
            } else {
                if(i<2)Uber(e,t,bump,dt,hq,"model","base",false);
                else if(i==2)Shadow(e,t,o,"shadow_direct_model",false);
            }break;
        case Kind::EnvironmentLightmapped:
            if(d.alpha_blend)Forward(e,"lmapE","lmapE",0);else PassBegin(e,"lmapE","lmapE",true);
            Sample(e,"s_base",t[0]);Sample(e,"s_lmap",t[1]);ClampLinear(e,"s_hemi",t[2]);
            Sample(e,"s_env",d.second_texture,Address::Clamp);break;
        }
    }
    return true;
}
std::string StateKey(const State& v)
{
    std::string s;Append32(s,v.fog);Append32(s,v.z_test);Append32(s,v.z_write);Append32(s,v.blend);
    Append32(s,std::uint32_t(v.blend_source));Append32(s,std::uint32_t(v.blend_destination));
    Append32(s,v.alpha_test);Append32(s,v.alpha_ref);Append32(s,v.lighting);return s;
}
std::string SamplerKey(const std::vector<Sampler>& v)
{
    std::string s;Append32(s,static_cast<std::uint32_t>(v.size()));
    for(const auto& a:v){AppendString(s,a.name);AppendString(s,a.texture);Append32(s,std::uint32_t(a.address));
        Append32(s,std::uint32_t(a.min_filter));Append32(s,std::uint32_t(a.mip_filter));Append32(s,std::uint32_t(a.mag_filter));Append32(s,a.projective);}
    return s;
}
}
