// Static surface velocity. Depth is the hardware NDC Z from the jittered main view.
Texture2D<float> depth : register(t0, space0);
RWTexture2D<float2> motion : register(u0, space1);

#define CAMERA_SPACE space2
#include "camera-motion.hlsli"

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    if (any(pixel >= renderSize))
        return;

    if (resetHistory != 0u || stationaryCamera != 0u)
    {
        motion[pixel] = float2(0.0, 0.0);
        return;
    }

    motion[pixel] = staticSurfaceMotion(pixel, depth.Load(int3(pixel, 0)));
}
