cbuffer Camera : register(b0, CAMERA_SPACE)
{
    column_major float4x4 inverseRasterViewProjection;
    column_major float4x4 previousViewProjection;
    uint2 renderSize;
    float2 jitterPixels;
    uint resetHistory;
    float clearDepth;
    uint stationaryCamera;
    float3 cameraDelta;
    column_major float4x4 currentViewProjection;
};

float2 projectDirectionMotion(float2 clipXY)
{
    // Reconstruct the unjittered world ray at infinity from two finite depths so sky
    // and clear-depth pixels emit exact rotational motion vectors on camera turns.
    float4 p0 = mul(inverseRasterViewProjection, float4(clipXY, 0.5, 1.0));
    float4 p1 = mul(inverseRasterViewProjection, float4(clipXY, 0.25, 1.0));
    if (abs(p0.w) <= 1e-7 || abs(p1.w) <= 1e-7)
        return 0;

    float3 dir = (p1.xyz / p1.w) - (p0.xyz / p0.w);
    float4 current = mul(currentViewProjection, float4(dir, 0.0));
    if (current.w < 0.0)
    {
        dir = -dir;
        current = -current;
    }
    float4 previous = mul(previousViewProjection, float4(dir, 0.0));
    if (!(current.w > 1e-6 && previous.w > 1e-6))
        return 0;

    float2 delta = previous.xy / previous.w - current.xy / current.w;
    return delta * float2(0.5, -0.5) * renderSize;
}

float2 staticSurfaceMotion(uint2 pixel, float z)
{
    if (resetHistory != 0 || stationaryCamera != 0 || !(z >= 0.0 && z <= 1.0))
        return 0;

    float2 uv = (float2(pixel) + 0.5) / renderSize;
    float2 clipXY = uv * float2(2, -2) + float2(-1, 1);
    if (z == clearDepth)
        return projectDirectionMotion(clipXY);

    float4 clip = float4(clipXY, z, 1);
    float4 world = mul(inverseRasterViewProjection, clip);
    float4 current = mul(currentViewProjection, world);
    // Both matrices use their own camera-relative world origin.
    world.xyz += cameraDelta * world.w;
    float4 previous = mul(previousViewProjection, world);
    if (!(current.w > 0.0 && previous.w > 0.0))
        return 0;

    // Both projections are unjittered. A static camera produces zero motion
    // even while its raster sample moves across the Halton sequence.
    float2 delta = previous.xy / previous.w - current.xy / current.w;
    return delta * float2(0.5, -0.5) * renderSize;
}
