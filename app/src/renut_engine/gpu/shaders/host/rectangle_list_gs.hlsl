// Xenos rectangle lists: every three vertices are three corners of a screen
// rectangle and the GPU makes the fourth. The host draws them as triangle lists
// through this shader, which emits each rectangle as a two-triangle strip.
//
// The three corners do not come in a fixed order. N&B's D3D writes its own
// (ClearRects_D3D, 0x821D3D20) as (left, top), (right, top), (right, bottom),
// the right angle at the second; N&B's full-screen passes draw (-1, 1),
// (1, 1), (-1, -1), the right angle at the first. So the shader finds the
// corner whose two edges are perpendicular, and the fourth corner is the one
// across the diagonal from it.
//
// The vertex layout is what XenosRecomp (RENUT_RECOMP) writes for every vertex
// shader and pixel shader: the position, then the 25 interpolators in this
// order, then the point sprite coordinate and size (see point_sprite_gs.hlsl).
// SPIR-V matches stages by location, which follows the order.

#include "../../../../../thirdparty/reblue-XenosRecomp/XenosRecomp/renut_interpolators.h"  // port 576: RENUT_INTERPOLATOR_TANGENT1

#if RENUT_INTERPOLATOR_POSITION1
#define RENUT_VARYINGS_POSITION1(X) X(float4, position1, POSITION1)
#else
#define RENUT_VARYINGS_POSITION1(X)
#endif

#if RENUT_INTERPOLATOR_TANGENT1
#define RENUT_VARYINGS_TANGENT1(X) X(float4, tangent1, TANGENT1)
#else
#define RENUT_VARYINGS_TANGENT1(X)
#endif

#if RENUT_INTERPOLATOR_COLOR2_4
#define RENUT_VARYINGS_COLOR2_4(X) X(float4, color2, COLOR2) X(float4, color3, COLOR3) X(float4, color4, COLOR4)
#else
#define RENUT_VARYINGS_COLOR2_4(X)
#endif

#define RENUT_VARYINGS(X) \
    X(float4, texcoord0, TEXCOORD0) \
    X(float4, texcoord1, TEXCOORD1) \
    X(float4, texcoord2, TEXCOORD2) \
    X(float4, texcoord3, TEXCOORD3) \
    X(float4, texcoord4, TEXCOORD4) \
    X(float4, texcoord5, TEXCOORD5) \
    X(float4, texcoord6, TEXCOORD6) \
    X(float4, texcoord7, TEXCOORD7) \
    X(float4, texcoord8, TEXCOORD8) \
    X(float4, texcoord9, TEXCOORD9) \
    X(float4, texcoord10, TEXCOORD10) \
    X(float4, texcoord11, TEXCOORD11) \
    X(float4, texcoord12, TEXCOORD12) \
    X(float4, texcoord13, TEXCOORD13) \
    X(float4, texcoord14, TEXCOORD14) \
    X(float4, texcoord15, TEXCOORD15) \
    X(float4, color0, COLOR0) \
    X(float4, color1, COLOR1) \
    X(float4, normal0, NORMAL0) \
    X(float4, normal1, NORMAL1) \
    X(float4, normal2, NORMAL2) \
    X(float4, tangent, TANGENT0) \
    X(float4, binormal, BINORMAL0) \
    X(float4, fog, FOG0) \
    X(float4, position2, POSITION2) \
    RENUT_VARYINGS_POSITION1(X) \
    RENUT_VARYINGS_TANGENT1(X) \
    RENUT_VARYINGS_COLOR2_4(X) \
    X(float2, pointCoord, POINTCOORD) \
    X(float, pointSize, POINTSIZE)

#define RENUT_FIELD(type, name, semantic) type name : semantic;
#define RENUT_OPPOSITE(type, name, semantic) d.name = a.name + b.name - c.name;
#define RENUT_COPY(type, name, semantic) o.name = v.name;

struct Vertex
{
    float4 position : SV_Position;
    RENUT_VARYINGS(RENUT_FIELD)
    // renut-ultimate (the user clip plane, every vertex shader writes it): passed through, so the GPU clips the sprite with it.
    float clipDistance : SV_ClipDistance0;
};

// ilomilo-nx (2026-11-25, ilomilo_renut_gs_no_clip): rectangle_list_noclip_gs.hlsl defines RENUT_GS_NO_CLIP and
// includes this file: the same rectangles with no clip distance written, for the draws whose vertex shader writes none
// (sasrt_gpu_clip_spec: no plane set, constant 929 = 0). This shader passed the vertex shader's unwritten output on:
// the console ignores it there (plume_deko3d's noUserClip turns the clip slot off), but Ryujinx clips with whatever
// the last stage writes, and cut ilomilo's depth-of-field rectangles into wedges. The fields are Vertex's, in its
// order, without clipDistance (a built-in: no location, so the others keep theirs).
#if defined(RENUT_GS_NO_CLIP)
struct OutVertex
{
    float4 position : SV_Position;
    RENUT_VARYINGS(RENUT_FIELD)
};

OutVertex Out(Vertex v)
{
    OutVertex o;
    o.position = v.position;
    RENUT_VARYINGS(RENUT_COPY)
    return o;
}
#else
typedef Vertex OutVertex;
#if defined(BANJO_DEKO3D) && defined(RENUT_DEKO3D_RECT_CLIP_ONE)
// Port 689 (prototype-nx, 2026-11-28; OFF, a compile-time define): uam (Mesa's nv50 back end) failed ("Error compiling
// program: -4") on a geometry shader that reads gl_in[].gl_ClipDistance of all three vertices (Opposite below does);
// any two compile. With RENUT_DEKO3D_RECT_CLIP_ONE this variant writes a clip distance of +1 (nothing clipped) instead of
// the vertex shader's: a rectangle list drawn under a user clip plane is drawn whole on deko3d, the same every time. The
// PC keeps the vertex shader's distances. Not verified on this base's console builds: turn it on only for a port whose
// rectangle_list_gs does not compile in uam.
Vertex Out(Vertex v) { v.clipDistance = 1.0; return v; }
#else
Vertex Out(Vertex v) { return v; }
#endif
#endif

// a + b - c for every output: the corner across the diagonal a-b from c.
Vertex Opposite(Vertex a, Vertex b, Vertex c)
{
    Vertex d;
    d.position = a.position + b.position - c.position;
    RENUT_VARYINGS(RENUT_OPPOSITE)
    d.clipDistance = a.clipDistance + b.clipDistance - c.clipDistance;  // renut-ultimate
    return d;
}

// Port 410 (2026-11-30; itc-nx's universal fix 01 "uam rectangle list GS registers", github.com/EN07Z/itc-nx 0a943f8f):
// the position is passed, not the whole vertex struct, for uam (deko3d's shader compiler). The same arithmetic.
float2 ScreenPosition(float4 pos)
{
    return pos.xy / pos.w;
}

// How far the corner at p is from a right angle: 0 when its edges to a and b
// are perpendicular; the other two corners of a rectangle are acute.
float Skew(float2 p, float2 a, float2 b)
{
    return abs(dot(a - p, b - p));
}

// The strip from the right angle c, then a and b, then the corner across the diagonal a-b.
void EmitRectangle(Vertex c, Vertex a, Vertex b, inout TriangleStream<OutVertex> output)
{
    output.Append(Out(c));
    output.Append(Out(a));
    output.Append(Out(b));
    output.Append(Out(Opposite(a, b, c)));
}

[maxvertexcount(4)]
void main(triangle Vertex input[3], inout TriangleStream<OutVertex> output)
{
    if (input[0].position.w == 0.0 && input[1].position.w == 0.0 && input[2].position.w == 0.0)
        return;
    const float2 p0 = ScreenPosition(input[0].position);
    const float2 p1 = ScreenPosition(input[1].position);
    const float2 p2 = ScreenPosition(input[2].position);
    const float s0 = Skew(p0, p1, p2);
    const float s1 = Skew(p1, p2, p0);
    const float s2 = Skew(p2, p0, p1);
    uint corner = 0;
    if (s1 < s0 && s1 <= s2)
        corner = 1;
    else if (s2 < s0 && s2 < s1)
        corner = 2;

    // Starting the strip from the right angle, in the given cyclic order,
    // keeps the winding of the three given vertices for both triangles.
    // Port 164 (from fnxf_xiii, its note of 2026-10-27): each corner by a constant index, one branch per right angle.
    // input[corner] with a run-time index made SPIRV-Cross copy the three vertices into a local array of structs
    // (fnxf_xiii: 52 KB of scratch a warp and 255 registers in uam's GS). The same vertices in the same order.
    if (corner == 0)
        EmitRectangle(input[0], input[1], input[2], output);
    else if (corner == 1)
        EmitRectangle(input[1], input[2], input[0], output);
    else
        EmitRectangle(input[2], input[0], input[1], output);
}
