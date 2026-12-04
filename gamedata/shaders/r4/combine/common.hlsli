
cbuffer CombineConstants : register(b0) {
 row_major float3x4 m_v2w;
 row_major float4x4 m_current;
 row_major float4x4 m_previous;
 float4 L_ambient, env_color, fog_color, fog_params;
 float4 Ldynamic_color, Ldynamic_dir, L_material;
 float4 e_barrier, e_weights, e_kernel, blur_params;
 float4 b_params, MiddleGray, weight[2], raster;
};
#define m_blur blur_params.xy
#define def_distort half(0.05f)
#define def_hdr half(8.h)
#define LUMINANCE_VECTOR half3(0.3f,0.48f,0.22f)
#ifdef USE_R2_STATIC_SUN
#define xmaterial half(1.0h/4.h)
#else
#define xmaterial half(L_material.w)
#endif
Texture2D<float4> s_position:register(t0);
Texture2D<float4> s_normal:register(t1);
Texture2D<float4> s_diffuse:register(t2);
Texture2D<float4> s_accumulator:register(t3);
Texture2D<float4> s_tonemap:register(t4);
Texture3D<float4> s_material:register(t5);
TextureCube<float4> env_s0:register(t6);
TextureCube<float4> env_s1:register(t7);
Texture2D<float4> s_image:register(t8);
Texture2D<float4> s_bloom:register(t9);
Texture2D<float4> s_distort:register(t10);
SamplerState point_clamp:register(s0);
SamplerState linear_clamp:register(s1);
SamplerState material_sampler:register(s2);
#define sampler_s_position point_clamp
#define sampler_s_normal point_clamp
#define sampler_s_diffuse point_clamp
#define sampler_s_accumulator point_clamp
#define sampler_s_tonemap point_clamp
#define sampler_s_material material_sampler
#define sampler_env_s0 linear_clamp
#define sampler_env_s1 linear_clamp
#define sampler_s_image linear_clamp
#define sampler_s_bloom linear_clamp
#define sampler_s_distort linear_clamp
#define tex2D(T,U) T.Sample(sampler_##T,(U).xy)
#define tex3D(T,U) T.Sample(sampler_##T,(U).xyz)
// D3D9's clamp-filtered cubemap keeps the bilinear footprint inside its chosen
// face. DX11 cube filtering is seamless across faces even with ADDRESS_CLAMP.
// Clamp only the minor face coordinates to texel centers before native sampling.
// This is resource sampling transport, not a change to the SoC light equation.
float4 SourceCubeClamp(TextureCube<float4> image,float3 direction) {
 uint width,height,levels;image.GetDimensions(0,width,height,levels);
 float3 magnitude=abs(direction);
 float maximum=max(magnitude.x,max(magnitude.y,magnitude.z));
 float3 face=direction/maximum;
 float edge=1-1.f/width;
 // D3D9 major-axis ties choose Z before Y before X (source GPU oracle).
 if(magnitude.z>=magnitude.x&&magnitude.z>=magnitude.y)face.xy=clamp(face.xy,-edge,edge);
 else if(magnitude.y>=magnitude.x)face.xz=clamp(face.xz,-edge,edge);
 else face.yz=clamp(face.yz,-edge,edge);
 return image.Sample(linear_clamp,face);
}
#define texCUBE(T,U) SourceCubeClamp(T,(U).xyz)
struct v2p {
 float4 hpos:SV_Position;
 float4 tc0:TEXCOORD0; float4 tc1:TEXCOORD1;
 float4 tc2:TEXCOORD2; float4 tc3:TEXCOORD3;
 float4 tc4:TEXCOORD4; float4 tc5:TEXCOORD5;
 float4 tc6:TEXCOORD6; float4 tc7:TEXCOORD7;
};
struct Vertex { float4 p:POSITION; float4 tc0:TEXCOORD0; float4 tc1:TEXCOORD1;
 float4 tc2:TEXCOORD2; float4 tc3:TEXCOORD3; float4 tc4:TEXCOORD4;
 float4 tc5:TEXCOORD5; float4 tc6:TEXCOORD6; float4 tc7:TEXCOORD7; };

void        tonemap              (out half4 low, out half4 high, half3 rgb, half scale)
{
        rgb     =      	rgb*scale       ;
#ifdef	USE_BRANCHING		
        low		=       rgb.xyzz		;
        high	=		low/def_hdr		;        
#else
        low		=       half4           (rgb,           0 )	;
        high	=       half4       	(rgb/def_hdr,   0 )	;		
#endif




}
half4		combine_bloom        (half3  low, half4 high)	{
        return        half4(low + high*high.a, 1.h);
}
half4 	plight_infinity		(half m, half3 source_point, half3 normal, half3 light_direction)       				{
  half3 N		= normal;							
  half3 V 		= -normalize	(source_point);					
  half3 L 		= -light_direction;						
  half3 H		= normalize	(L+V);						
  return tex3D 		(s_material,	half3( dot(L,N), dot(H,N), m ) );		
}
void        hmodel                 (out half3 hdiffuse, out half3 hspecular, half m, half h, half s, float3 source_point, half3 normal)
{
        
        half3         nw                         = mul                 (m_v2w,normal);
        half         hscale                 = h;                                
#ifdef         USE_GAMMA_22
                        hscale                = (hscale*hscale);        
#endif

        
        float3        v2pointL        		= normalize        (source_point);
        half3         v2point               = mul                (m_v2w,v2pointL);
        half3        vreflect        		= reflect         (v2point,nw);
        half         hspec                 	= .5h+.5h*dot        (vreflect,v2point);

        
          half4         light                = tex3D                (s_material, half3(hscale, hspec, m) );                

        
        half3         e0d               = texCUBE         (env_s0,nw);
        half3         e1d               = texCUBE         (env_s1,nw);
        half3         env_d             = env_color.xyz*lerp(e0d,e1d,env_color.w)        ;
					env_d*=env_d;		
        hdiffuse                        = env_d * light.xyz + L_ambient.rgb;

        
                        vreflect.y      = vreflect.y*2-1;                                                        
        half3         e0s               = texCUBE         (env_s0,vreflect);
        half3         e1s               = texCUBE         (env_s1,vreflect);
        half3         env_s             = env_color.xyz*lerp(e0s,e1s,env_color.w)        ;
					env_s*=env_s;		
        hspecular                       = env_s*light.w*s;                
}
#ifndef	MBLUR_H
#define MBLUR_H

#ifndef 	USE_MBLUR
half3 	mblur	(float2 UV, half3 pos, half3 c_original)	{ return c_original; }
#else




		

#define MBLUR_SAMPLES 	half(12)
#define MBLUR_CLAMP	half(0.001)

half3 	mblur	(float2 UV, half3 pos, half3 c_original)	{
	half4 	pos4		= half4	(pos,1.h);

	half4 	p_current	= mul	(m_current,	pos4);
	half4 	p_previous 	= mul	(m_previous,	pos4);
	half2 	p_velocity 	= m_blur * ( (p_current.xy/p_current.w)-(p_previous.xy/p_previous.w) );
		p_velocity	= clamp	(p_velocity,-MBLUR_CLAMP,+MBLUR_CLAMP);

	
	
	half3 	blurred 	= 	c_original	;
        	blurred 	+= 	tex2D(s_image, p_velocity * 1.h  + UV).rgb;
		blurred		+= 	tex2D(s_image, p_velocity * 2.h  + UV).rgb;
		blurred		+= 	tex2D(s_image, p_velocity * 3.h  + UV).rgb;
		blurred		+= 	tex2D(s_image, p_velocity * 4.h  + UV).rgb;
        	blurred 	+= 	tex2D(s_image, p_velocity * 5.h  + UV).rgb;
		blurred		+= 	tex2D(s_image, p_velocity * 6.h  + UV).rgb;
		blurred		+= 	tex2D(s_image, p_velocity * 7.h  + UV).rgb;
		blurred		+= 	tex2D(s_image, p_velocity * 8.h  + UV).rgb;
        	blurred 	+= 	tex2D(s_image, p_velocity * 9.h  + UV).rgb;
		blurred		+= 	tex2D(s_image, p_velocity * 10.h + UV).rgb;
		blurred		+= 	tex2D(s_image, p_velocity * 11.h + UV).rgb;
	return 	blurred/MBLUR_SAMPLES;
}
#endif

#endif
