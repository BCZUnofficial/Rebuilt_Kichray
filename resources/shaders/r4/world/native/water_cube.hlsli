
TextureCube native_s_env0:register(t2);SamplerState sampler_s_env0:register(s2);
TextureCube native_s_env1:register(t3);SamplerState sampler_s_env1:register(s3);
// D3D9 cube CLAMP does not blend neighboring faces. Retain the established
// source face selection (equal-major ties Z/Y/X) and texel-center edge clamp.
float4 NativeWaterCube(TextureCube image,SamplerState samplerState,float3 direction){
 uint width,height,levels;image.GetDimensions(0,width,height,levels);
 float3 magnitude=abs(direction);float maximum=max(magnitude.x,max(magnitude.y,magnitude.z));
 float3 face=direction/maximum;float edge=1-1.f/width;
 if(magnitude.z>=magnitude.x&&magnitude.z>=magnitude.y)face.xy=clamp(face.xy,-edge,edge);
 else if(magnitude.y>=magnitude.x)face.xz=clamp(face.xz,-edge,edge);
 else face.yz=clamp(face.yz,-edge,edge);
 return image.Sample(samplerState,face);
}
#define texCUBE(s,uv) NativeWaterCube(native_##s,sampler_##s,(uv).xyz)
