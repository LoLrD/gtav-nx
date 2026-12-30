#include "utility.hlsli"

float4 main(float4 position : SV_Position) : SV_Target0
{
    const float4 layer = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)].Load(int3(position.xy, 0));
    if (!any(layer))
        discard;
    return layer * (2.0 - layer.a);
}
