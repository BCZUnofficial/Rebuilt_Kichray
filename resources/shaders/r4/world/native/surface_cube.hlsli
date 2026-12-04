
TextureCube native_s_env:register(t1);SamplerState sampler_s_env:register(s1);
float4 NativeSourceCube(TextureCube image,SamplerState samplerState,float3 direction){
 uint width,height,levels;image.GetDimensions(0,width,height,levels);
 float3 magnitude=abs(direction);float maximum=max(magnitude.x,max(magnitude.y,magnitude.z));
 float3 face=direction/maximum;float edge=1-1.f/width;
 if(magnitude.z>=magnitude.x&&magnitude.z>=magnitude.y)face.xy=clamp(face.xy,-edge,edge);
 else if(magnitude.y>=magnitude.x)face.xz=clamp(face.xz,-edge,edge);
 else face.yz=clamp(face.yz,-edge,edge);
 return image.Sample(samplerState,face);
}
#define texCUBE(s,uv) NativeSourceCube(native_##s,sampler_##s,(uv).xyz)
