#include "common.h"

p_flat main (v_detail v, float4 m0, float4 m1, float4 m2, float4 c0)
{
    p_flat O;

    // Transform pos to world coords
    float4 pos;
    pos.x = dot(m0, v.pos);
    pos.y = dot(m1, v.pos);
    pos.z = dot(m2, v.pos);
    pos.w = 1.0;

    float  base   = m1.w;
    float  dp     = calc_cyclic(dot(pos, wave));
    float  H      = max(0.0, pos.y - base);
    float  frac   = v.misc.z * consts.x;
    float  inten  = H * dp;
    float2 result = calc_xz_wave(dir2D.xz * inten, frac);

    // Дуговой наклон травы при порывах ветра без растяжения стеблей
    float bend_y = dot(result, result) * (0.45 / max(H, 0.25));
    pos = float4(pos.x + result.x, pos.y - bend_y, pos.z + result.y, 1.0);

    // Сферическая нормаль куста в мировых координатах
    float3 norm;
    norm.x = pos.x - m0.w;
    norm.y = pos.y - m1.w + 0.75f;
    norm.z = pos.z - m2.w;

    // Исправлено: (float3x3)m_WV вместо 4x4 m_WV, чтобы позиция камеры не искажала освещение травы
    float4 Pp  = mul(m_WVP, pos);
    O.hpos     = Pp;
    O.N        = normalize(mul((float3x3)m_WV, normalize(norm)));
    float3 Pe  = mul(m_WV, pos).xyz;
    O.tcdh     = float4((v.misc * consts).xyyy);

#if defined(USE_R2_STATIC_SUN)
    O.tcdh.w   = c0.x;
#endif
    O.position = float4(Pe, c0.w);

    return O;
}
