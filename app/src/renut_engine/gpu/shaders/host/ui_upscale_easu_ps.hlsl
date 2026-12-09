#include "utility.hlsli"
#include "../../../../../thirdparty/fsr1/ffx_fsr1.hlsli"

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> source = g_Textures[g_Push.textureIndex];
    const float3 color = FsrEasu(source, uv * g_Push.translate - 0.5, int2(g_Push.translate) - 1);
    const float alpha = source.SampleLevel(g_Samplers[g_Push.samplerIndex], uv, 0).a;
    return float4(color, alpha);
}
