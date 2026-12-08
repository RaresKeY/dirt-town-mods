// Clean-room SM 6.2 fullscreen triangle vertex shader matching Dirt Town's clip/UV/NDC convention.

struct FsOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
    float2 ndc : TEXCOORD1;
};

FsOut main(uint vid : SV_VertexID) {
    float u = (float)((vid << 1u) & 2u);
    float v = (float)(vid & 2u);
    FsOut o;
    o.pos = float4(u * 2.0f - 1.0f, v * 2.0f - 1.0f, 0.0f, 1.0f);
    o.uv  = float2(u, 1.0f - v);
    o.ndc = float2(u * 2.0f - 1.0f, v * 2.0f - 1.0f);
    return o;
}
