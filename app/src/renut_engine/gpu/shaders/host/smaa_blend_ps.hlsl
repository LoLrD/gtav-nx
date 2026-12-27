// banjo-nx (2026-10-21, banjo_renut_smaa): SMAA pass 3, neighbourhood blending of the colour copy (textureIndex) with the
// weights (param0's bits), written into the game's target (its alpha kept: the pipeline writes red, green, blue).
#include "smaa.hlsli"

float Luma(float3 color)
{
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

#define Texel(x, y) SMAASampleLevelZeroOffset(SmaaTexture(g_Push.textureIndex), input.uv, int2(x, y)).rgb

float3 WithoutCheckerboard(SmaaPSInput input, float3 centre, float3 blended)
{
    const float3 up = Texel(0, -1), down = Texel(0, 1), left = Texel(-1, 0), right = Texel(1, 0);
    const float4 near = Luma(centre) - float4(Luma(up), Luma(left), Luma(down), Luma(right));
    const float2 contrast = min(abs(near.xy), abs(near.zw));
    float2 margin = min(min(contrast - g_Push.param1, near.xy * near.zw), 0.5 * contrast - abs(near.xy - near.zw));
    [branch]
    if (max(margin.x, margin.y) <= 0.0)
        return blended;
    const float4 far = Luma(centre) - float4(Luma(Texel(0, -2)), Luma(Texel(-2, 0)), Luma(Texel(0, 2)), Luma(Texel(2, 0)));
    margin = min(margin, 0.5 * contrast - max(abs(far.xy), abs(far.zw)));
    const float2 lines = float2(margin.x > 0.0 ? 1.0 : 0.0, margin.y > 0.0 ? 1.0 : 0.0);
    const float count = lines.x + lines.y;
    return count == 0.0 ? blended : 0.5 * centre + (0.25 / count) * (lines.x * (up + down) + lines.y * (left + right));
}

// banjo-nx: only the pixels it can change pass the depth mask (smaa_edge_ps.hlsl): tested before the shader.
[earlydepthstencil]
float4 main(SmaaPSInput input) : SV_Target0
{
    float4 offset;
    SMAANeighborhoodBlendingVS(input.uv, offset);
    const float3 centre = Texel(0, 0);
    float4 color = SMAANeighborhoodBlendingPS(input.uv, offset, SmaaTexture(g_Push.textureIndex),
                                              SmaaTexture(asuint(g_Push.param0)));
    [branch]
    if (g_Push.param1 > 0.0)
        color.rgb = WithoutCheckerboard(input, centre, color.rgb);
    return color;
}
