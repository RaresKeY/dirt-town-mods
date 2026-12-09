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

float3 blendColumnPrecise(float4 bones[320], uint4 offset, float4 weights)
{
    precise float3 column = bones[offset.x].xyz * weights.x + bones[offset.y].xyz * weights.y;
    column += bones[offset.z].xyz * weights.z;
    column += bones[offset.w].xyz * weights.w;
    return column;
}

float4 projectPrecise(float4 mvp[4], float4 bones[320], float3 position, uint4 joints, float4 weights)
{
    const uint4 offset = joints * 4;
    // Preserve the stock operation order so replay can use an equal-depth test.
    precise float3 model = blendColumnPrecise(bones, offset, weights) * position.x;
    model = mad(blendColumnPrecise(bones, offset + 1, weights), position.y, model);
    model = mad(blendColumnPrecise(bones, offset + 2, weights), position.z, model);
    model += blendColumnPrecise(bones, offset + 3, weights);

    precise float4 clip = mvp[0] * model.x;
    clip = mad(mvp[1], model.y, clip);
    clip = mad(mvp[2], model.z, clip);
    clip += mvp[3];
    return clip;
}

float3 blendColumnFast(float4 bones[320], uint4 offset, float4 weights)
{
    float3 column = bones[offset.x].xyz * weights.x;
    column = mad(bones[offset.y].xyz, weights.y, column);
    column = mad(bones[offset.z].xyz, weights.z, column);
    column = mad(bones[offset.w].xyz, weights.w, column);
    return column;
}

float4 projectFast(float4 mvp[4], float4 bones[320], float3 position, uint4 joints, float4 weights)
{
    const uint4 offset = joints * 4;
    float3 model = blendColumnFast(bones, offset, weights) * position.x;
    model = mad(blendColumnFast(bones, offset + 1, weights), position.y, model);
    model = mad(blendColumnFast(bones, offset + 2, weights), position.z, model);
    model += blendColumnFast(bones, offset + 3, weights);

    float4 clip = mvp[0] * model.x;
    clip = mad(mvp[1], model.y, clip);
    clip = mad(mvp[2], model.z, clip);
    return clip + mvp[3];
}

VertexOutput skin_vertex_main(float3 position : TEXCOORD0, uint4 joints : TEXCOORD3, float4 weights : TEXCOORD4)
{
    VertexOutput output;
    output.position = projectPrecise(currentMvp, currentBones, position, joints, weights);
    output.previous = projectFast(previousMvp, previousBones, position, joints, weights);
    output.viewport = viewportAndJitter;
    return output;
}
