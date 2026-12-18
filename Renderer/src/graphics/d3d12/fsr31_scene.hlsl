#define UNPACK_ROOT_SIGNATURE \
    "RootConstants(num32BitConstants=7, b0), SRV(t0), SRV(t1), " \
    "DescriptorTable(UAV(u0, numDescriptors=2))"
#define COMPOSITE_ROOT_SIGNATURE \
    "RootConstants(num32BitConstants=7, b0), " \
    "DescriptorTable(SRV(t2, numDescriptors=3), UAV(u2, offset=5)), " \
    "StaticSampler(s0, filter=FILTER_MIN_MAG_LINEAR_MIP_POINT, " \
    "addressU=TEXTURE_ADDRESS_CLAMP, addressV=TEXTURE_ADDRESS_CLAMP, addressW=TEXTURE_ADDRESS_CLAMP)"

cbuffer SceneParameters : register(b0) {
    uint2 input_size;
    uint2 output_size;
    uint before_bytes;
    uint after_bytes;
    uint color_layout;
};

ByteAddressBuffer packed_before : register(t0);
ByteAddressBuffer packed_after : register(t1);
Texture2D<float4> before_hud : register(t2);
Texture2D<float4> after_hud : register(t3);
Texture2D<float4> reconstructed : register(t4);
RWTexture2D<float4> before_out : register(u0);
RWTexture2D<float4> after_out : register(u1);
RWTexture2D<float4> composed : register(u2);
SamplerState scene_sampler : register(s0);

uint TiledOffset(uint2 pixel) {
    const uint x = pixel.x, y = pixel.y;
    const uint major = ((x >> 5) + (y >> 5) * ((input_size.x + 31) >> 5)) << 9;
    const uint minor = ((x & 7) + ((y & 14) << 2)) << 2;
    const uint mixed = major + ((minor & ~15u) << 1) + (minor & 15u) + ((y & 1u) << 4);
    return ((mixed & ~511u) << 3) + ((y & 16u) << 7) + ((mixed & 448u) << 2) +
           (((((y & 8u) >> 2) + (x >> 3)) & 3u) << 6) + (mixed & 63u);
}

float4 Decode(uint word) {
    const uint endian = color_layout & 3u;
    if (endian & 2u) word = (word >> 16) | (word << 16);
    if (endian == 1u || endian == 2u) {
        word = ((word & 0xff00ff00u) >> 8) | ((word & 0x00ff00ffu) << 8);
    }
    if (color_layout & (1u << 24)) {
        word = (word & 0xff00ff00u) | ((word & 0xffu) << 16) | ((word >> 16) & 0xffu);
    }
    return float4(word & 255u, (word >> 8) & 255u, (word >> 16) & 255u, 255u) / 255.0f;
}

[RootSignature(UNPACK_ROOT_SIGNATURE)]
[numthreads(8, 8, 1)]
void Unpack(uint3 thread_id : SV_DispatchThreadID) {
    const uint2 pixel = thread_id.xy;
    if (any(pixel >= input_size)) return;
    const uint offset = TiledOffset(pixel);
    before_out[pixel] = offset < before_bytes ? Decode(packed_before.Load(offset)) : 0.0f;
    after_out[pixel] = offset < after_bytes ? Decode(packed_after.Load(offset)) : 0.0f;
}

[RootSignature(COMPOSITE_ROOT_SIGNATURE)]
[numthreads(8, 8, 1)]
void Composite(uint3 thread_id : SV_DispatchThreadID) {
    const uint2 pixel = thread_id.xy;
    if (any(pixel >= output_size)) return;
    const float2 uv = (float2(pixel) + 0.5f) / float2(output_size);
    const float3 before = before_hud.SampleLevel(scene_sampler, uv, 0).rgb;
    const float3 after = after_hud.SampleLevel(scene_sampler, uv, 0).rgb;
    const float3 scene = reconstructed.Load(int3(pixel, 0)).rgb;
    const float3 hud_change = abs(after - before);
    const float strength = max(hud_change.r, max(hud_change.g, hud_change.b));
    // The guest has already blended the HUD. Preserve the native result where
    // it visibly changed the image; adding scene detail there can show through
    // black panels and opaque tutorial illustrations.
    const float scene_weight = 1.0f - smoothstep(2.0f / 255.0f, 12.0f / 255.0f, strength);
    composed[pixel] = float4(saturate(after + (scene - before) * scene_weight), 1.0f);
}
