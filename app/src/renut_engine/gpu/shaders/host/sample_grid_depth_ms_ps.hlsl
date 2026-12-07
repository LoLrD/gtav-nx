#define UTILITY_OWN_TEXTURE_TABLE
#include "utility.hlsli"

Texture2DMS<float> g_DepthMS[] : register(t0, space0);

float main(float4 position : SV_Position) : SV_Depth
{
    const uint2 pixel = uint2(position.xy);
    uint s = (pixel.x & 1u) | ((pixel.y & 1u) << 1);
    if (asuint(g_Push.param1) == 2u)
        s = pixel.y & 1u;
    return g_DepthMS[NonUniformResourceIndex(g_Push.textureIndex)].Load(int2(pixel >> 1), int(s));
}
