#include "hbao_common.hlsli"

bool PositionAt(int2 pixel, float3 center, float2 pixel_scale, float2 center_ray, int2 offset, out float3 delta)
{
    int2 tap = pixel + offset;
    delta = 0.0;
    if (any(tap < 0) || any(tap >= int2(ao_raster.xy))) return false;
    float raw = ao_depth.Load(int3(tap,0));
    if (!WorldDepth(raw)) return false;
    float z = EyeZ(raw);
    delta = float3((center_ray + float2(offset) * pixel_scale) * z - center.xy, z - center.z);
    return true;
}

float3 SurfaceAxis(int2 pixel, float3 center, float2 scale, float2 ray, int2 axis)
{
    float3 previous, next;
    bool left = PositionAt(pixel,center,scale,ray,-axis,previous);
    bool right = PositionAt(pixel,center,scale,ray,axis,next);
    if (left && (!right || dot(previous,previous) < dot(next,next))) return -previous;
    return right ? next : 0.0;
}

bool RecoverHorizonTap(int2 pixel, float3 center, float2 scale, float2 ray,
                       int2 offset, float radius, out float3 delta)
{
    float nearest = 1e30;
    float2 tap_ray = ray + float2(offset) * scale;
    int2 tap = pixel + offset;
    int reach = max(2, max(abs(offset.x),abs(offset.y)));
    [loop] for(int i=0;i<4;++i)
    {
        int2 dir_side = (i == 0) ? int2(-1, 0) : ((i == 1) ? int2(1, 0) : ((i == 2) ? int2(0, -1) : int2(0, 1)));
        int2 side = dir_side * reach;
        int2 probe = tap + side;
        if(any(probe < 0) || any(probe >= int2(ao_raster.xy))) continue;
        float raw = ao_depth.Load(int3(probe,0));
        if(!WorldDepth(raw)) continue;
        float z = EyeZ(raw);
        if(abs(z-center.z) >= radius) continue;
        float3 neighbor_delta = float3(tap_ray*(z-center.z) + float2(offset)*scale*center.z
                                     + float2(side)*scale*z, z-center.z);
        if(dot(neighbor_delta,neighbor_delta) >= radius*radius) continue;

        int2 next = probe + dir_side;
        int2 last = next + dir_side;
        if(any(last<0) || any(last>=int2(ao_raster.xy))) continue;
        float raw1 = ao_depth.Load(int3(next,0));
        float raw2 = ao_depth.Load(int3(last,0));
        if(!WorldDepth(raw1) || !WorldDepth(raw2)) continue;
        float slope = raw1 - raw;
        float predicted_raw = raw - slope*reach;
        if(!WorldDepth(predicted_raw)) continue;
        float predicted = EyeZ(predicted_raw);
        // Жёсткий допуск 0.08 * radius: не достраиваем фантомные тени за тонкими трубами и перилами
        if(abs(predicted-z)>0.08*radius || abs(predicted-center.z)>=radius) continue;

        float uncertainty = abs((raw2-raw1)-slope)*reach*predicted*predicted/abs(ao_params.y);
        if(uncertainty>0.01*radius) continue;
        nearest = min(nearest,predicted);
    }
    delta = 0;
    if(nearest == 1e30) return false;
    delta = float3(tap_ray*(nearest-center.z)+float2(offset)*scale*center.z,nearest-center.z);
    return true;
}

float FastAcos(float x)
{
    float res = -0.156583 * abs(x) + 1.570796;
    res *= sqrt(max(0.0, 1.0 - abs(x)));
    return x >= 0.0 ? res : (3.14159265 - res);
}

// Интеграл видимой полусферы GTAO для угла от касательной плоскости до препятствия
float IntegrateGtaoSector(float h_angle, float n_angle, float sin_n, float cos_n)
{
    return 0.25 * (-cos(2.0 * h_angle - n_angle) + cos_n + 2.0 * h_angle * sin_n);
}

float4 EvaluateHbao(int2 pixel, float raw, float3 authored, bool fast_fallback = false)
{
    float2 scale = PixelToEyeScale();
    float2 ray = pixel * scale - float2(ao_raster.z,-ao_raster.w);
    float3 center = float3(ray,1.0) * EyeZ(raw);
    float3 view = -normalize(center);
    float n2 = dot(authored,authored);
    authored = n2 > 1e-8 ? authored * rsqrt(n2) : view;
    float2 packed = PackGuideNormal(authored);
    float radius = ao_params.z;
    float2 projected = radius / (abs(scale) * center.z);
    if (min(projected.x,projected.y) < 1.25 || ao_params.w <= 0.0) return float4(1,center.z,packed);

    float3 dx = SurfaceAxis(pixel, center, scale, ray, int2(1,0));
    float3 dy = SurfaceAxis(pixel, center, scale, ray, int2(0,1));
    float3 geometric = cross(dx,dy);
    float area2 = dot(geometric,geometric);
    float3 n = authored;
    if (area2 > 1e-14 && max(dot(dx,dx),dot(dy,dy)) < 0.25 * radius * radius)
        n = geometric * rsqrt(area2);
    if (dot(n,view) < 0.0) n = -n;

    float clamp_scale = min(1.0, max(24.0, 0.06 * ao_raster.y) / max(projected.x, projected.y));
    projected *= clamp_scale;
    float effective_radius = radius * clamp_scale;
    float eff_r2 = effective_radius * effective_radius;

    // Статический поворот направлений по экрану (IGN)
    float angle = 6.2831853 * frac(52.9829189 * frac(dot(float2(pixel), float2(0.06711056, 0.00583715))));
    float rs, rc;
    sincos(angle, rs, rc);
    float2x2 rot = float2x2(rc, -rs, rs, rc);

    const float3 step_vec = float3(0.14, 0.42, 0.82);

    float visibility_sum = 0.0;
    [unroll] for (int i=0;i<4;++i)
    {
        float2 base_dir = (i == 0) ? float2(0.92388, 0.38268) :
                         ((i == 1) ? float2(-0.38268, 0.92388) :
                         ((i == 2) ? float2(-0.92388, -0.38268) : float2(0.38268, -0.92388)));
        float2 span = mul(base_dir, rot) * projected;
        float3 azimuth = float3(span * scale,0.0);
        azimuth = normalize(azimuth - view * dot(azimuth,view));

        // Проекция нормали на плоскость луча и взгляда
        float3 ortho_dir = cross(azimuth, view);
        float3 proj_n = n - ortho_dir * dot(n, ortho_dir);
        float proj_n_len = max(length(proj_n), 1e-5);
        float cos_n = clamp(dot(proj_n, view) / proj_n_len, -1.0, 1.0);
        float sin_n = sign(dot(proj_n, azimuth)) * sqrt(max(0.0, 1.0 - cos_n * cos_n));
        float n_angle = FastAcos(cos_n) * sign(dot(proj_n, azimuth));

        // Угол касательной плоскости (полностью открытое небо без препятствий)
        float tangent_horizon = clamp(n_angle - 1.5707963, -1.5707963, 1.5707963);
        // Начальный порог с небольшим bias (0.06 рад), чтобы плоские стены никогда не самозатенялись
        float h_max = tangent_horizon + 0.06;

        [unroll] for (int k=0;k<3;++k)
        {
            float step_k = (k == 0) ? step_vec.x : ((k == 1) ? step_vec.y : step_vec.z);
            int2 offset = (int2)round(span * step_k);
            float3 d;
            if (!PositionAt(pixel,center,scale,ray,offset,d)) continue;
            bool recovered = false;
            [branch] if(d.z < -effective_radius)
            {
                if (fast_fallback) continue;
                if(!RecoverHorizonTap(pixel,center,scale,ray,offset,effective_radius,d)) continue;
                recovered = true;
            }
            float d2 = dot(d,d);
            float min_lift = (recovered ? 0.035 : 0.015) * effective_radius;
            if (d2 < 1e-9 || d2 >= eff_r2 || dot(d,n) <= min_lift) continue;

            // В GTAO угол h отсчитывается от вектора взгляда view в сторону azimuth:
            // чем ближе препятствие к камере (выше над поверхностью), тем МЕНЬШЕ угол h_angle!
            float cos_h = clamp(dot(view, d) * rsqrt(d2), -1.0, 1.0);
            float h_angle = -FastAcos(cos_h); // отрицательный угол в сторону -azimuth, переводим в систему tangent_horizon

            // Переводим высоту препятствия в угол подъёма над касательной плоскостью [0 .. pi/2]
            float sin_elevation = clamp(dot(n, d) * rsqrt(d2), 0.0, 1.0);
            float elevation_angle = 1.5707963 - FastAcos(sin_elevation);
            float candidate_h = tangent_horizon + elevation_angle;

            float falloff = saturate(1.0 - d2 / eff_r2);
            candidate_h = lerp(h_max, candidate_h, falloff * falloff);
            h_max = max(h_max, candidate_h);
        }

        // Нормализуем видимость по полностью открытой полусфере:
        // Если препятствий нет (h_max <= tangent_horizon + 0.06), видимость равна СТРОГО 1.0!
        float open_vis = IntegrateGtaoSector(1.5707963, 0.0, 0.0, 1.0); // = 0.5 (эталон открытой полусферы)
        float occ_angle = clamp(h_max - (tangent_horizon + 0.06), 0.0, 1.5707963);
        // Косинусно-взвешенное затенение по углу подъёма препятствия (0 на плоскости, 1 в углу 90 град)
        float sector_ao = sin(occ_angle) * sin(occ_angle);
        visibility_sum += (1.0 - sector_ao);
    }

    float raw_ao = saturate(visibility_sum * 0.25);
    float visibility = pow(raw_ao, max(0.01, ao_params.w));
    return float4(visibility, center.z, packed);
}
