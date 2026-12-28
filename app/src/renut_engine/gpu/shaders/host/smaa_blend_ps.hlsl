// banjo-nx (2026-10-21, banjo_renut_smaa): SMAA pass 3, neighbourhood blending of the colour copy (textureIndex) with the
// weights (param0's bits), written into the game's target (its alpha kept: the pipeline writes red, green, blue).
#include "smaa.hlsli"

float Luma(float3 color)
{
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

#define Texel(x, y) SMAASampleLevelZeroOffset(SmaaTexture(g_Push.textureIndex), input.uv, int2(x, y)).rgb

bool CheckerboardPossible(float2 uv)
{
    const float2 halfTexel = 0.5 * g_Push.scale;
    const float4 before = SmaaTexture(g_Push.textureIndex).GatherGreen(SMAA_LINEAR_SAMPLER, uv - halfTexel);
    const float4 after = SmaaTexture(g_Push.textureIndex).GatherGreen(SMAA_LINEAR_SAMPLER, uv + halfTexel);
    const float2 low = min(before.zx, after.xz), high = max(before.zx, after.xz);
    const float2 beyond = max(low - before.y, before.y - high) - max(0.5 * g_Push.param1, high - low);
    return max(beyond.x, beyond.y) > 0.0;
}

float3 EvenLine(float3 centre, float3 before, float3 after, float farBefore, float farAfter,
                inout float count)
{
    const float here = Luma(centre);
    const float2 near = here - float2(Luma(before), Luma(after));
    const float contrast = min(abs(near.x), abs(near.y));
    const float uneven = max(abs(near.x - near.y), max(abs(here - farBefore), abs(here - farAfter)));
    if (min(min(contrast - g_Push.param1, near.x * near.y), 0.5 * contrast - uneven) <= 0.0)
        return 0.0;
    count += 1.0;
    return before + after;
}

bool EvenCheckerboard(SmaaPSInput input, out float3 color)
{
    const float3 centre = Texel(0, 0);
    float count = 0.0;
    color = EvenLine(centre, Texel(0, -1), Texel(0, 1), Luma(Texel(0, -2)), Luma(Texel(0, 2)), count);
    color += EvenLine(centre, Texel(-1, 0), Texel(1, 0), Luma(Texel(-2, 0)), Luma(Texel(2, 0)), count);
    color = 0.5 * centre + (0.25 / max(count, 1.0)) * color;
    return count > 0.0;
}

// banjo-nx: only the pixels it can change pass the depth mask (smaa_edge_ps.hlsl): tested before the shader.
[earlydepthstencil]
float4 main(SmaaPSInput input) : SV_Target0
{
    float3 even;
    [branch]
    if (g_Push.param1 > 0.0 && CheckerboardPossible(input.uv) && EvenCheckerboard(input, even))
        return float4(even, 1.0);
    float4 offset;
    SMAANeighborhoodBlendingVS(input.uv, offset);
    return SMAANeighborhoodBlendingPS(input.uv, offset, SmaaTexture(g_Push.textureIndex),
                                      SmaaTexture(asuint(g_Push.param0)));
}
