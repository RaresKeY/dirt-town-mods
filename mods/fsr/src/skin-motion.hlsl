cbuffer Draw : register(b0, space1)
{
    float4 currentMvp[4];
    float4 previousMvp[4];
    float4 viewportAndJitter;
};

cbuffer CurrentBones : register(b1, space1)
{
    float4 currentBones[320];
};

cbuffer PreviousBones : register(b2, space1)
{
    float4 previousBones[320];
};

struct VertexOutput
{
    float4 position : SV_Position;
    float4 previous : TEXCOORD0;
    nointerpolation float4 viewport : TEXCOORD1;
};

float3 blendColumn(float4 bones[320], uint4 offset, float4 weights)
{
    precise float3 column = bones[offset.x].xyz * weights.x + bones[offset.y].xyz * weights.y;
    column += bones[offset.z].xyz * weights.z;
    column += bones[offset.w].xyz * weights.w;
    return column;
}

float4 project(float4 mvp[4], float4 bones[320], float3 position, uint4 joints, float4 weights)
{
    const uint4 offset = joints * 4;
    // Preserve the stock operation order so replay can use an equal-depth test.
    precise float3 model = blendColumn(bones, offset, weights) * position.x;
    model = mad(blendColumn(bones, offset + 1, weights), position.y, model);
    model = mad(blendColumn(bones, offset + 2, weights), position.z, model);
    model += blendColumn(bones, offset + 3, weights);

    precise float4 clip = mvp[0] * model.x;
    clip = mad(mvp[1], model.y, clip);
    clip = mad(mvp[2], model.z, clip);
    clip += mvp[3];
    return clip;
}

VertexOutput skin_vertex_main(float3 position : TEXCOORD0, uint4 joints : TEXCOORD3, float4 weights : TEXCOORD4)
{
    VertexOutput output;
    output.position = project(currentMvp, currentBones, position, joints, weights);
    output.previous = project(previousMvp, previousBones, position, joints, weights);
    output.viewport = viewportAndJitter;
    return output;
}
