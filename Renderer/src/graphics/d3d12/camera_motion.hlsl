#ifdef MAJIN_TILED_DEPTH
#define CAMERA_MOTION_ROOT_SIGNATURE \
    "RootConstants(num32BitConstants=28, b0), " \
    "DescriptorTable(SRV(t0)), DescriptorTable(UAV(u0)), DescriptorTable(UAV(u1))"
#else
#define CAMERA_MOTION_ROOT_SIGNATURE \
    "RootConstants(num32BitConstants=24, b0), " \
    "DescriptorTable(SRV(t0), UAV(u0))"
#endif

cbuffer CameraMotion : register(b0) {
    uint2 render_size;
    uint history_valid;
    float depth_clear_value;
    row_major float4x4 current_to_previous;
    float2 current_jitter_px;
    float2 jitter_padding;
#ifdef MAJIN_TILED_DEPTH
    uint depth_byte_count;
    uint depth_pitch;
    uint depth_endian;
    uint depth_is_float;
#endif
};

#ifdef MAJIN_TILED_DEPTH
ByteAddressBuffer scene_depth : register(t0);
RWTexture2D<float> decoded_depth : register(u1);

float LoadDepth(uint2 pixel) {
    // Same addressing as texture_util::GetTiledOffset2D for 32-bit texels.
    const uint x = pixel.x, y = pixel.y;
    const uint major = ((x >> 5) + (y >> 5) * ((depth_pitch + 31) >> 5)) << 9;
    const uint minor = ((x & 7) + ((y & 14) << 2)) << 2;
    const uint mixed = major + ((minor & ~15u) << 1) + (minor & 15) + ((y & 1) << 4);
    const uint offset = ((mixed & ~511u) << 3) + ((y & 16) << 7) + ((mixed & 448) << 2) +
                        (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (mixed & 63);
    if ((offset >> 2) >= (depth_byte_count >> 2)) return depth_clear_value;
    uint word = scene_depth.Load(offset);
    if (depth_endian & 2) word = (word >> 16) | (word << 16);
    if (depth_endian == 1 || depth_endian == 2) {
        word = ((word & 0xff00ff00u) >> 8) | ((word & 0x00ff00ffu) << 8);
    }
    const uint depth = word >> 8;
    if (depth_is_float == 0) return float(depth) / 16777215.0f;
    // The D3D12 host viewport stores Xenos float24 depth at half scale.
    const uint exponent = depth >> 20;
    const float fraction = float(depth & 0xfffffu) / 1048576.0f;
    return exponent == 0 ? fraction / 32768.0f : (1.0f + fraction) * exp2(float(exponent) - 16.0f);
}
#else
Texture2D<float> scene_depth : register(t0);
#endif
RWTexture2D<float2> camera_motion : register(u0);

[RootSignature(CAMERA_MOTION_ROOT_SIGNATURE)]
[numthreads(8, 8, 1)]
void main(uint3 thread_id : SV_DispatchThreadID) {
    const uint2 pixel = thread_id.xy;
    if (any(pixel >= render_size)) return;

    float2 motion = 0.0f;
#ifdef MAJIN_TILED_DEPTH
    const float depth = LoadDepth(pixel);
    decoded_depth[pixel] = depth;
#else
    const float depth = scene_depth.Load(int3(pixel, 0));
#endif
    if (history_valid != 0 && isfinite(depth) && depth >= 0.0f && depth <= 1.0f &&
        depth != depth_clear_value) {
        // The transform operates in whole-surface coordinates with D3D12 depth.
        // Recover the unjittered position of the point sampled at this pixel.
        const float2 center = float2(pixel) + 0.5f - current_jitter_px;
        const float2 ndc = (center / float2(render_size)) * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
        const float4 previous = mul(current_to_previous, float4(ndc, depth, 1.0f));
        if (all(isfinite(previous)) && previous.w > 1e-6f) {
            const float2 delta_ndc = previous.xy / previous.w - ndc;
            const float2 candidate = delta_ndc * float2(0.5f, -0.5f) * float2(render_size);
            // Current-to-previous, in render pixels, with neither frame's jitter.
            // Offscreen history is preserved so consumers can reject it.
            if (all(isfinite(candidate)) && all(abs(candidate) <= 65504.0f)) motion = candidate;
        }
    }
    camera_motion[pixel] = motion;
}
