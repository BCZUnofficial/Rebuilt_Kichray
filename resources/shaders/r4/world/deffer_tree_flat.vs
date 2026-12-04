#include "common.h"

p_flat main (v_tree I)
{
	p_flat o;

	// Transform to world coords
	float3 pos = mul(m_xform, I.P).xyz;

	float base  = m_xform._24;
	float dp    = calc_cyclic(wave.w + dot(pos, (float3)wave));
	float H     = max(0.0, pos.y - base);
	float frac  = I.tc.z * consts.x;
	float inten = H * dp;
	float2 result = calc_xz_wave(wind.xz * inten, frac);
#ifdef USE_TREEWAVE
	result = 0;
#endif
	// Лёгкий дуговой наклон веток вниз при порывах ветра вместо растяжения по горизонтали
	float bend_y = dot(result, result) * (0.35 / max(H, 0.5));
	float4 f_pos = float4(pos.x + result.x, pos.y - bend_y, pos.z + result.y, 1.0);

	float3 Pe   = mul(m_V, f_pos).xyz;
	float  hemi = I.Nh.w * c_scale.w + c_bias.w;
	o.hpos      = mul(m_VP, f_pos);
	o.N         = normalize(mul((float3x3)m_xform_v, unpack_bx2(I.Nh)));
	o.tcdh      = float4((I.tc * consts).xyyy);
	o.position  = float4(Pe, hemi);

#if defined(USE_R2_STATIC_SUN) && !defined(USE_LM_HEMI)
	float suno = I.Nh.w * c_sun.x + c_sun.y;
	o.tcdh.w   = suno;
#endif

#ifdef USE_TDETAIL
	o.tcdbump = o.tcdh.xy * dt_params.xy;
#endif

	return o;
}
