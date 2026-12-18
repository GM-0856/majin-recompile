#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace {

ComPtr<ID3D12Resource> Resource(ID3D12Device* device, D3D12_RESOURCE_DESC desc,
                                D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    ComPtr<ID3D12Resource> resource;
    device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                    IID_PPV_ARGS(&resource));
    return resource;
}

D3D12_RESOURCE_DESC Texture(UINT width, UINT height, DXGI_FORMAT format,
                              D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Flags = flags;
    return desc;
}

D3D12_RESOURCE_DESC Buffer(UINT64 bytes) {
    auto desc = Texture(1, 1, DXGI_FORMAT_UNKNOWN);
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = bytes;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return desc;
}

void Transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    list->ResourceBarrier(1, &barrier);
}

D3D12_TEXTURE_COPY_LOCATION Location(ID3D12Resource* resource,
                                     const D3D12_PLACED_SUBRESOURCE_FOOTPRINT* footprint = nullptr) {
    D3D12_TEXTURE_COPY_LOCATION location{};
    location.pResource = resource;
    if (footprint) {
        location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        location.PlacedFootprint = *footprint;
    } else {
        location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    }
    return location;
}

template <typename Pixel>
bool Upload(ID3D12Device* device, ID3D12GraphicsCommandList* list, ID3D12Resource* texture,
            ComPtr<ID3D12Resource>& staging, Pixel pixel) {
    const auto desc = texture->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    staging = Resource(device, Buffer(bytes), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    const D3D12_RANGE none{};
    void* data = nullptr;
    if (!staging || FAILED(staging->Map(0, &none, &data))) return false;
    for (UINT y = 0; y < desc.Height; ++y) {
        auto* row = static_cast<uint8_t*>(data) + y * footprint.Footprint.RowPitch;
        for (UINT x = 0; x < desc.Width; ++x) {
            const uint32_t word = pixel(x, y);
            std::memcpy(row + 4 * x, &word, sizeof(word));
        }
    }
    staging->Unmap(0, nullptr);
    const auto src = Location(staging.Get(), &footprint), dst = Location(texture);
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    Transition(list, texture, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    return true;
}

}  // namespace
