cbuffer Camera : register(b0, CAMERA_SPACE)
{
    float4 reprojRow0;
    float4 reprojRow1;
    float4 reprojRow3;
    float4 skyRow0;
    float4 skyRow1;
    float4 skyRow3;
    uint2 renderSize;
    float2 jitterClip;
    float2 invRenderSize;
    float2 halfRenderSize;
    uint resetHistory;
    float clearDepth;
    uint stationaryCamera;
    uint _pad0;
};

float2 staticSurfaceMotion(uint2 pixel, float z)
{
    if (resetHistory != 0u || stationaryCamera != 0u || !(z >= 0.0 && z <= 1.0))
        return float2(0.0, 0.0);

    const float2 uv = (float2(pixel) + 0.5) * invRenderSize;
    const float2 clipXY = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    // current = P_curr * P_jit^-1 * (clipXY, z, 1) = (clipXY - jitterClip, z, 1)
    const float2 currentNdc = clipXY - jitterClip;

    if (z == clearDepth)
    {
        const float3 skyClip = float3(clipXY, 1.0);
        const float prevW = dot(skyRow3.xyz, skyClip);
        if (!(prevW > 1e-6))
            return float2(0.0, 0.0);
        const float2 prevXY = float2(dot(skyRow0.xyz, skyClip), dot(skyRow1.xyz, skyClip));
        return (prevXY * rcp(prevW) - currentNdc) * halfRenderSize;
    }

    const float4 clip = float4(clipXY, z, 1.0);
    const float prevW = dot(reprojRow3, clip);
    if (!(prevW > 0.0))
        return float2(0.0, 0.0);
    const float2 prevXY = float2(dot(reprojRow0, clip), dot(reprojRow1, clip));
    return (prevXY * rcp(prevW) - currentNdc) * halfRenderSize;
}
