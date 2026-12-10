// Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
#pragma once

#define FSR_RCAS_LIMIT (0.25 - (1.0 / 16.0))

float FsrRcpLo(float a)
{
    return asfloat(0x7ef07ebbu - asuint(a));
}

float FsrRsqLo(float a)
{
    return asfloat(0x5f347d74u - (asuint(a) >> 1u));
}

float FsrRcpMed(float a)
{
    const float b = asfloat(0x7ef19fffu - asuint(a));
    return b * (-b * a + 2.0);
}

float FsrLuma2(float3 c)
{
    return c.b * 0.5 + (c.r * 0.5 + c.g);
}

float3 FsrLoad(Texture2D<float4> source, int2 p, int2 last)
{
    return source.Load(int3(clamp(p, int2(0, 0), last), 0)).rgb;
}

void FsrEasuSet(inout float2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE)
{
    const float dc = lD - lC;
    const float cb = lC - lB;
    float lenX = FsrRcpLo(max(abs(dc), abs(cb)));
    const float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = saturate(abs(dirX) * lenX);
    lenX *= lenX;
    len += lenX * w;
    const float ec = lE - lC;
    const float ca = lC - lA;
    float lenY = FsrRcpLo(max(abs(ec), abs(ca)));
    const float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = saturate(abs(dirY) * lenY);
    lenY *= lenY;
    len += lenY * w;
}

void FsrEasuTap(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len, float lob, float clp, float3 c)
{
    float2 v;
    v.x = off.x * dir.x + off.y * dir.y;
    v.y = off.x * -dir.y + off.y * dir.x;
    v *= len;
    const float d2 = min(v.x * v.x + v.y * v.y, clp);
    float wB = 2.0 / 5.0 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 25.0 / 16.0 * wB - (25.0 / 16.0 - 1.0);
    const float w = wB * wA;
    aC += c * w;
    aW += w;
}

float3 FsrEasu(Texture2D<float4> source, float2 pp, int2 last)
{
    const float2 fp = floor(pp);
    pp -= fp;
    const int2 f = int2(fp);
    const float3 b = FsrLoad(source, f + int2(0, -1), last);
    const float3 c = FsrLoad(source, f + int2(1, -1), last);
    const float3 e = FsrLoad(source, f + int2(-1, 0), last);
    const float3 fC = FsrLoad(source, f, last);
    const float3 g = FsrLoad(source, f + int2(1, 0), last);
    const float3 h = FsrLoad(source, f + int2(2, 0), last);
    const float3 i = FsrLoad(source, f + int2(-1, 1), last);
    const float3 j = FsrLoad(source, f + int2(0, 1), last);
    const float3 k = FsrLoad(source, f + int2(1, 1), last);
    const float3 l = FsrLoad(source, f + int2(2, 1), last);
    const float3 n = FsrLoad(source, f + int2(0, 2), last);
    const float3 o = FsrLoad(source, f + int2(1, 2), last);
    const float bL = FsrLuma2(b);
    const float cL = FsrLuma2(c);
    const float eL = FsrLuma2(e);
    const float fL = FsrLuma2(fC);
    const float gL = FsrLuma2(g);
    const float hL = FsrLuma2(h);
    const float iL = FsrLuma2(i);
    const float jL = FsrLuma2(j);
    const float kL = FsrLuma2(k);
    const float lL = FsrLuma2(l);
    const float nL = FsrLuma2(n);
    const float oL = FsrLuma2(o);
    float2 dir = float2(0.0, 0.0);
    float len = 0.0;
    FsrEasuSet(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    FsrEasuSet(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    FsrEasuSet(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    FsrEasuSet(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
    const float2 dir2 = dir * dir;
    float dirR = dir2.x + dir2.y;
    const bool zro = dirR < 1.0 / 32768.0;
    dirR = FsrRsqLo(dirR);
    dirR = zro ? 1.0 : dirR;
    dir.x = zro ? 1.0 : dir.x;
    dir *= dirR;
    len = len * 0.5;
    len *= len;
    const float stretch = (dir.x * dir.x + dir.y * dir.y) * FsrRcpLo(max(abs(dir.x), abs(dir.y)));
    const float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    const float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    const float clp = FsrRcpLo(lob);
    const float3 min4 = min(min(fC, g), min(j, k));
    const float3 max4 = max(max(fC, g), max(j, k));
    float3 aC = float3(0.0, 0.0, 0.0);
    float aW = 0.0;
    FsrEasuTap(aC, aW, float2(0.0, -1.0) - pp, dir, len2, lob, clp, b);
    FsrEasuTap(aC, aW, float2(1.0, -1.0) - pp, dir, len2, lob, clp, c);
    FsrEasuTap(aC, aW, float2(-1.0, 1.0) - pp, dir, len2, lob, clp, i);
    FsrEasuTap(aC, aW, float2(0.0, 1.0) - pp, dir, len2, lob, clp, j);
    FsrEasuTap(aC, aW, float2(0.0, 0.0) - pp, dir, len2, lob, clp, fC);
    FsrEasuTap(aC, aW, float2(-1.0, 0.0) - pp, dir, len2, lob, clp, e);
    FsrEasuTap(aC, aW, float2(1.0, 1.0) - pp, dir, len2, lob, clp, k);
    FsrEasuTap(aC, aW, float2(2.0, 1.0) - pp, dir, len2, lob, clp, l);
    FsrEasuTap(aC, aW, float2(2.0, 0.0) - pp, dir, len2, lob, clp, h);
    FsrEasuTap(aC, aW, float2(1.0, 0.0) - pp, dir, len2, lob, clp, g);
    FsrEasuTap(aC, aW, float2(1.0, 2.0) - pp, dir, len2, lob, clp, o);
    FsrEasuTap(aC, aW, float2(0.0, 2.0) - pp, dir, len2, lob, clp, n);
    return min(max4, max(min4, aC * (1.0 / aW)));
}

float4 FsrRcas(Texture2D<float4> source, int2 sp, int2 last, float sharpness)
{
    const float3 b = FsrLoad(source, sp + int2(0, -1), last);
    const float3 d = FsrLoad(source, sp + int2(-1, 0), last);
    const float4 ee = source.Load(int3(sp, 0));
    const float3 e = ee.rgb;
    const float3 f = FsrLoad(source, sp + int2(1, 0), last);
    const float3 h = FsrLoad(source, sp + int2(0, 1), last);
    const float3 mn4 = min(min(b, d), min(f, h));
    const float3 mx4 = max(max(b, d), max(f, h));
    const float3 hitMin = select(mx4 > 0.0, min(mn4, e) / (4.0 * mx4), float3(1.0, 1.0, 1.0));
    const float3 hitMax = select(mn4 < 1.0, (1.0 - max(mx4, e)) / (4.0 * mn4 - 4.0), float3(-1.0, -1.0, -1.0));
    const float3 lobeRGB = max(-hitMin, hitMax);
    const float lobe = max(-FSR_RCAS_LIMIT, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * sharpness;
    const float rcpL = FsrRcpMed(4.0 * lobe + 1.0);
    return float4((lobe * b + lobe * d + lobe * h + lobe * f + e) * rcpL, ee.a);
}
