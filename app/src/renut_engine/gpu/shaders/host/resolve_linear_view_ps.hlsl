#include "utility.hlsli"

float4 main(float4 position : SV_Position) : SV_Target0
{
    const uint2 pixel = uint2(position.xy);
    const uint tiles = asuint(g_Push.param0);
    const uint row = tiles * (pixel.y & 31u) + (pixel.x >> 5);
    const uint t = ((row & 31u) << 5) | (pixel.x & 31u);
    const uint in_x = (t & 3u) | ((t >> 1) & 12u) | ((((t >> 5) ^ (t >> 8)) & 1u) << 4);
    const uint in_y = ((t >> 2) & 1u) | ((t >> 5) & 30u);
    const uint2 texel = uint2(((row >> 5) << 5) + in_x, (pixel.y & ~31u) + in_y);
    return g_Textures[NonUniformResourceIndex(g_Push.textureIndex)].Load(int3(int2(texel), 0));
}
