Texture2D<float2> sun_contact_edges : register(t21);

// Reject an interior mesh diagonal unless its half-plane agrees with the
// depth classification on both sides, over the complete neighbourhood.
float SurfaceCasterDisagreement(float4 occupancy, float4 distances)
{
    float4 errors = max(0.0, -(2.0 * occupancy - 1.0) * distances);
    return max(max(errors.x,errors.y),max(errors.z,errors.w));
}

bool SurfaceCasterFootprint(int2 base, float2 f, float4 a, float4 b, float4 c, float4 d, out float occlusion)
{
    occlusion = 0.0;
    float4 occupancy = a + b + c + d;
    float count = dot(occupancy,1.0);
    if (count < .9 || count > 15.1) return false;
    float4 blocks[4] = {a,b,c,d};
    float best = -1.;
    [loop] for (int block=0; block<4; ++block) {
        int2 origin = int2((block&1)*2-1, (block>>1)*2-1);
        [unroll] for (int i=0; i<4; ++i) {
            if (blocks[block][i] < .95) continue;
            int2 cell = origin + int2(i&1,i>>1);
            float2 packed = sun_contact_edges.Load(int3(base+cell,0));
            float len = length(packed);
            if (len < .99) continue;
            float2 n = packed/len;
            float atBase = len-1.0 - dot(n,float2(cell));
            float4 da = atBase + float4(-n.x-n.y,-n.y,-n.x,0.);
            float bad = max(SurfaceCasterDisagreement(a,da), SurfaceCasterDisagreement(b,da+2.*n.x));
            bad = max(bad, max(SurfaceCasterDisagreement(c,da+2.*n.y),SurfaceCasterDisagreement(d,da+2.*(n.x+n.y))));
            if (bad > .075) continue;
            // A line supported by the adjacent geometry is reliable even when
            // all four central texel centres lie on the same side of it.
            float score = 2.0 - bad*8.0 - .05*abs(atBase+dot(n,float2(.5,.5)));
            if (score <= best) continue;
            best = score;
            occlusion = smoothstep(-.45,.45,atBase+dot(n,f));
        }
    }
    return best>=0.;
}
