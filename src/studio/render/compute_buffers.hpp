#pragma once
#include <SDL3/SDL.h>
#include <memory>
#include <stdexcept>
#include <utility>

namespace retas::studio::compute {
using Device = std::unique_ptr<SDL_GPUDevice, decltype(&SDL_DestroyGPUDevice)>;
template <class T, auto release> struct Drop {
    SDL_GPUDevice* device{};
    void operator()(T* p) const { release(device, p); }
};
template <class T, auto release> using Handle = std::unique_ptr<T, Drop<T, release>>;
using Pipeline = Handle<SDL_GPUComputePipeline, SDL_ReleaseGPUComputePipeline>;
using Buffer = Handle<SDL_GPUBuffer, SDL_ReleaseGPUBuffer>;
using Transfer = Handle<SDL_GPUTransferBuffer, SDL_ReleaseGPUTransferBuffer>;
using Fence = Handle<SDL_GPUFence, SDL_ReleaseGPUFence>;
template <class T> T check(T value) {
    if (!value)
        throw std::runtime_error(SDL_GetError());
    return value;
}
// Metal device setup can allocate SDL's per-thread error buffer even on
// success. Our workers use std::thread and std::async, outside SDL's wrapper.
inline void register_worker_cleanup() {
    if (SDL_IsMainThread())
        return;
    struct Cleanup {
        ~Cleanup() { SDL_CleanupTLS(); }
    };
    static thread_local Cleanup cleanup;
    (void)cleanup;
}
inline Device create_device() {
    register_worker_cleanup();
    struct Properties {
        SDL_PropertiesID id = check(SDL_CreateProperties());
        ~Properties() { SDL_DestroyProperties(id); }
    } p;
#ifdef __APPLE__
    check(SDL_SetStringProperty(p.id, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "metal"));
    check(SDL_SetBooleanProperty(p.id, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, true));
#else
    check(SDL_SetStringProperty(p.id, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan"));
    check(SDL_SetBooleanProperty(p.id, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true));
#endif
    for (auto key : {SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN,
                     SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN,
                     SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN,
                     SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN})
        check(SDL_SetBooleanProperty(p.id, key, false));
    return Device(check(SDL_CreateGPUDeviceWithProperties(p.id)), SDL_DestroyGPUDevice);
}
struct Command {
    SDL_GPUDevice* device;
    SDL_GPUCommandBuffer* cmd;
    explicit Command(SDL_GPUDevice* d) : device(d) {
        register_worker_cleanup();
        cmd = check(SDL_AcquireGPUCommandBuffer(d));
    }
    ~Command() {
        if (cmd)
            SDL_CancelGPUCommandBuffer(cmd);
    }
    void submit() {
        Fence fence(check(SDL_SubmitGPUCommandBufferAndAcquireFence(std::exchange(cmd, nullptr))), {device});
        auto* raw = fence.get();
        check(SDL_WaitForGPUFences(device, true, &raw, 1));
    }
};
struct Pair {
    Buffer buffer;
    Transfer transfer;
    Uint32 capacity{};
    void reserve(SDL_GPUDevice* d, std::size_t bytes, bool upload) {
        if (bytes <= capacity)
            return;
        if (bytes > UINT32_MAX)
            throw std::length_error("Image buffer exceeds the GPU transfer size");
        SDL_GPUBufferCreateInfo device_info{};
        device_info.size = Uint32(bytes);
        device_info.usage =
            upload ? SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ : SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
        SDL_GPUTransferBufferCreateInfo transfer_info{};
        transfer_info.size = device_info.size;
        transfer_info.usage = upload ? SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD : SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        buffer = Buffer(check(SDL_CreateGPUBuffer(d, &device_info)), {d});
        transfer = Transfer(check(SDL_CreateGPUTransferBuffer(d, &transfer_info)), {d});
        capacity = Uint32(bytes);
    }
    void copy(Command& cmd, Uint32 bytes, bool upload) {
        auto* pass = check(SDL_BeginGPUCopyPass(cmd.cmd));
        SDL_GPUTransferBufferLocation t{transfer.get(), 0};
        SDL_GPUBufferRegion b{buffer.get(), 0, bytes};
        if (upload)
            SDL_UploadToGPUBuffer(pass, &t, &b, false);
        else
            SDL_DownloadFromGPUBuffer(pass, &b, &t);
        SDL_EndGPUCopyPass(pass);
    }
};
struct Mapped {
    SDL_GPUDevice* d;
    SDL_GPUTransferBuffer* transfer;
    Uint32* data;
    Mapped(SDL_GPUDevice* device, Pair& p)
        : d(device), transfer(p.transfer.get()),
          data(static_cast<Uint32*>(check(SDL_MapGPUTransferBuffer(d, transfer, false)))) {}
    ~Mapped() { SDL_UnmapGPUTransferBuffer(d, transfer); }
};
inline Pipeline kernel(SDL_GPUDevice* device, const void* shader, std::size_t size, unsigned readers,
                       unsigned group_x = 8, unsigned group_y = 8) {
    SDL_GPUComputePipelineCreateInfo info{};
    info.code = reinterpret_cast<const Uint8*>(shader);
    info.code_size = size;
#ifdef __APPLE__
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    info.entrypoint = "main0";
#else
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.entrypoint = "main";
#endif
    info.num_readonly_storage_buffers = readers;
    info.num_readwrite_storage_buffers = 1;
    info.num_uniform_buffers = 1;
    info.threadcount_x = group_x;
    info.threadcount_y = group_y;
    info.threadcount_z = 1;
    return Pipeline(check(SDL_CreateGPUComputePipeline(device, &info)), {device});
}
}  // namespace retas::studio::compute
