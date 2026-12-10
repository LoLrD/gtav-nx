#include "deko3d.hlsli"

struct ResolveFetchPush
{
    uint textureIndex;
    uint size;
    uint layout;
    uint destBase;
    uint first;
    uint end;
    uint scale;
    uint pad;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<ResolveFetchPush> g_Push;
#else
ConstantBuffer<ResolveFetchPush> g_Push : register(b0, space2);
#endif

Texture2D<float4> g_Textures[] : register(t0, space0);
RWByteAddressBuffer g_Words : register(u0, space1);

uint TiledOffset2D(uint x, uint y, uint pitch, uint log2Bytes)
{
    const uint tilesPerRow = (pitch + 31u) >> 5;
    const uint shift = log2Bytes + 6u;
    const uint tile = (((x >> 5) + (y >> 5) * tilesPerRow) << shift) & 0x1FFFFFFFu;
    const uint micro = (((x & 7u) + ((y << 2) & 0x18u)) << shift) >> 6;
    const uint a = 2u * (tile + (micro & ~0xFu)) + (micro & 0xFu) + (((y >> 3) & 1u) << shift) + ((y & 1u) << 4);
    const uint b = ((2u * ((x >> 3) + ((y >> 2) & 2u))) & 6u) + ((y >> 4) & 1u);
    return ((b & 1u) << 11) + (((a >> 6) & 7u) << 8) + ((b & ~1u) << 5) + ((a & ~0x1FFu) << 3) + (a & 0x3Fu);
}

uint Swap(uint value, uint endian)
{
    const uint swap8in16 = ((value & 0x00FF00FFu) << 8) | ((value >> 8) & 0x00FF00FFu);
    if (endian == 1u)
        return swap8in16;
    if (endian == 2u)
        return (swap8in16 << 16) | (swap8in16 >> 16);
    if (endian == 3u)
        return (value << 16) | (value >> 16);
    return value;
}

uint HostCoord(uint guest)
{
    const uint numerator = g_Push.scale & 0xFFFFu;
    const uint denominator = g_Push.scale >> 16;
    return BANJO_UDIV((2u * guest + 1u) * numerator, 2u * denominator);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (g_Push.size & 0xFFFFu) || id.y >= (g_Push.size >> 16))
        return;
    const uint pitch = g_Push.layout & 0xFFFFu;
    const uint at = (g_Push.layout & 0x10000u) != 0u ? TiledOffset2D(id.x, id.y, pitch, 3u) : (id.y * pitch + id.x) * 8u;
    if (at < g_Push.first || at + 8u > g_Push.end)
        return;
    Texture2D<float4> source = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)];
    uint width, height;
    source.GetDimensions(width, height);
    const uint2 host = min(uint2(HostCoord(id.x), HostCoord(id.y)), uint2(width, height) - 1u);
    const float4 view = source.Load(int3(host, 0));
    const uint endian = (g_Push.layout >> 17) & 3u;
    const uint low = f32tof16(view.x) | (f32tof16(view.y) << 16);
    const uint high = f32tof16(view.z) | (f32tof16(view.w) << 16);
    g_Words.Store(g_Push.destBase + at, Swap(low, endian));
    g_Words.Store(g_Push.destBase + at + 4u, Swap(high, endian));
}
