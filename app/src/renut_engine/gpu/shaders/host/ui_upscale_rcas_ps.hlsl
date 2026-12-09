#include "utility.hlsli"
#include "../../../../../thirdparty/fsr1/ffx_fsr1.hlsli"

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    return FsrRcas(g_Textures[g_Push.textureIndex], int2(position.xy), int2(g_Push.translate) - 1, g_Push.param0);
}
