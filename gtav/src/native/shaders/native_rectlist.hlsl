// gtav - native renderer: Xenos rect lists. Each rectangle arrives as three corners; the fourth
// is the one opposite the corner with the right angle (the vertex facing the longest edge), and
// every interpolator is extrapolated the same way. The vertex layout matches XenosRecomp's
// vertex shader outputs: position, TEXCOORD0-15, COLOR0-1.

struct Vertex {
    float4 position : SV_Position;
    float4 texcoord[16] : TEXCOORD0;
    float4 color[2] : COLOR0;
};

Vertex Fourth(Vertex a, Vertex b, Vertex corner) {
    Vertex r;
    r.position = a.position + b.position - corner.position;
    [unroll] for (uint i = 0; i < 16; i++) r.texcoord[i] = a.texcoord[i] + b.texcoord[i] - corner.texcoord[i];
    [unroll] for (uint j = 0; j < 2; j++) r.color[j] = a.color[j] + b.color[j] - corner.color[j];
    return r;
}

float Distance2(float4 a, float4 b) {
    float2 d = a.xy / a.w - b.xy / b.w;
    return dot(d, d);
}

bool Rejected(float4 p) {
    return !(p.w > 0.0) || any(isnan(p)) || any(isinf(p));
}

void Emit(Vertex corner, Vertex a, Vertex b, inout TriangleStream<Vertex> stream) {
    stream.Append(corner);
    stream.Append(a);
    stream.Append(b);
    stream.Append(Fourth(a, b, corner));
    stream.RestartStrip();
}

[maxvertexcount(4)]
void main(triangle Vertex v[3], inout TriangleStream<Vertex> stream) {
    // Rejected rects: GTA's tiled lighting collapses the tiles a light variant skips to
    // (0,0,0,0). On Xenos they cover nothing; emitted here, w = 0 vertices reach the host
    // rasterizer as screen-centre points and the strip becomes a wedge across the screen.
    // Like the SDK's rect-list shader (which drops primitives with NaN positions), cull them.
    if (Rejected(v[0].position) || Rejected(v[1].position) || Rejected(v[2].position))
        return;
    float d01 = Distance2(v[0].position, v[1].position);
    float d12 = Distance2(v[1].position, v[2].position);
    float d20 = Distance2(v[2].position, v[0].position);
    // Constant indices only: a run-time v[c] made SPIR-V copy the three vertices into a local
    // array (on deko3d 236 registers and 29 KB of scratch a warp).
    if (d12 >= d01 && d12 >= d20)
        Emit(v[0], v[1], v[2], stream);
    else if (d20 >= d01)
        Emit(v[1], v[2], v[0], stream);
    else
        Emit(v[2], v[0], v[1], stream);
}
