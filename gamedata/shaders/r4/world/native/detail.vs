struct NativeInput
{
    float3 position : POSITION0;
    int4 misc : TEXCOORD0;
    float4 row0 : INSTANCE_ROW0;
    float4 row1 : INSTANCE_ROW1;
    float4 row2 : INSTANCE_ROW2;
    float2 lighting : INSTANCE_LIGHT0;
};

p_flat main(NativeInput input)
{
    v_detail v;
    v.pos = float4(input.position,1);
    v.misc = input.misc;
    p_flat o = SourceVS(v,input.row0,input.row1,input.row2,input.lighting.xxxy);
    o.hpos.xy += o.hpos.w*native_raster.xy;
    return o;
}
