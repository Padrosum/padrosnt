// Between pntvk.dll in a Windows process on x86-64 Linux (driver/radeon) and the kernel (kernel/src/hostvk.cpp), which has the
// computer's own Vulkan driver loaded in the same process. D3DKMTEscape carries it; everything else is a plain call.
#pragma once
#include <cstdint>

namespace hostvk {

struct Escape {
    static constexpr uint32_t kMagic = 0x56484E50;  // "PNHV"
    // Instance, Device: asks vkGetInstanceProcAddr / vkGetDeviceProcAddr with `handle` for `name`.
    enum Op : uint32_t { Instance = 1, Device = 2 };
    uint32_t magic = kMagic;
    uint32_t op = 0;
    uint64_t handle = 0;
    uint64_t name = 0;    // char*, zero-terminated
    uint64_t result = 0;  // a function in the Windows calling convention, or 0
};

}  // namespace hostvk
