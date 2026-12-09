// Replay opaque meshes with the original vertex layout and camera-relative MVPs.
struct Pose
{
    float4 mvp[4];
    float4 modelBasis[3];
    float4 bevel;
};

cbuffer Draw : register(b0, space1)
{
    Pose currentPose;
    Pose previousPose;
    float4 viewportAndJitter;
};

struct VertexOutput
{
    float4 position : SV_Position;
    float4 previous : TEXCOORD0;
    nointerpolation float4 viewport : TEXCOORD1;
};

float4 project(Pose pose, float3 position, float3 normal)
{
    float3 basisX = pose.modelBasis[0].xyz;
    float3 basisY = pose.modelBasis[1].xyz;
    float3 basisZ = pose.modelBasis[2].xyz;
    float3 scale = sqrt(float3(dot(basisX, basisX), dot(basisY, basisY), dot(basisZ, basisZ)));
    float3 bevel = min(pose.bevel.x / max(scale, 0.001), 0.35);
    float3 local = position - bevel * sign(position) * (abs(normal) < 0.5);
    float4 clip = pose.mvp[0] * local.x;
    clip = mad(pose.mvp[1], local.y, clip);
    clip = mad(pose.mvp[2], local.z, clip);
    return clip + pose.mvp[3];
}

float4 projectPrecise(Pose pose, float3 position, float3 normal)
{
    // Preserve stock operation order so replay matches the main depth pass under EQUAL depth test.
    precise float3 basisX = pose.modelBasis[0].xyz;
    precise float3 basisY = pose.modelBasis[1].xyz;
    precise float3 basisZ = pose.modelBasis[2].xyz;
    precise float3 scale = sqrt(float3(dot(basisX, basisX), dot(basisY, basisY), dot(basisZ, basisZ)));
    precise float3 bevel = min(pose.bevel.x / max(scale, 0.001), 0.35);
    precise float3 local = position - bevel * sign(position) * (abs(normal) < 0.5);
    precise float4 clip = pose.mvp[0] * local.x;
    clip = mad(pose.mvp[1], local.y, clip);
    clip = mad(pose.mvp[2], local.z, clip);
    clip += pose.mvp[3];
    return clip;
}

VertexOutput vertex_main(float3 position : TEXCOORD0, float3 normal : TEXCOORD1)
{
    VertexOutput output;
    precise float4 pos = projectPrecise(currentPose, position, normal);
    output.position = pos;
    output.previous = project(previousPose, position, normal);
    output.viewport = viewportAndJitter;
    return output;
}

[earlydepthstencil]
float2 pixel_main(VertexOutput input) : SV_Target0
{
    if (!(input.previous.w > 0.0))
        discard;
    const float2 previousNdc = input.previous.xy * rcp(input.previous.w);
    // viewport.xy = (0.5*W, -0.5*H), viewport.zw = (0.5*W + dJitterX, 0.5*H + dJitterY).
    return mad(previousNdc, input.viewport.xy, input.viewport.zw) - input.position.xy;
}
