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

VertexOutput vertex_main(float3 position : TEXCOORD0, float3 normal : TEXCOORD1)
{
    VertexOutput output;
    output.position = project(currentPose, position, normal);
    output.previous = project(previousPose, position, normal);
    output.viewport = viewportAndJitter;
    return output;
}

float2 pixel_main(VertexOutput input) : SV_Target0
{
    if (!(input.previous.w > 0.0))
        discard;
    const float2 previousNdc = input.previous.xy / input.previous.w;
    const float2 previousPixel = (previousNdc * float2(0.5, -0.5) + 0.5) * input.viewport.xy;
    // Both MVPs are rasterized. Undo the two frame offsets in display-axis pixels.
    return previousPixel - input.position.xy + input.viewport.zw;
}
