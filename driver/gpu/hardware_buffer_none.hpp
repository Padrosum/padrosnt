#pragma once
// Linux on a computer has no AHardwareBuffer. vkGetAndroidHardwareBufferPropertiesANDROID is not there either, so that
// this way to share memory (server.cpp) is never taken; it only has to compile.
#include <cstdint>

struct AHardwareBuffer;
struct AHardwareBuffer_Desc {
    uint32_t width, height, layers, format;
    uint64_t usage;
    uint32_t stride, rfu0;
    uint64_t rfu1;
};
enum : uint32_t { AHARDWAREBUFFER_FORMAT_BLOB = 0x21 };
enum : uint64_t {
    AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN = 3,
    AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN = 3 << 4,
    AHARDWAREBUFFER_USAGE_GPU_DATA_BUFFER = 1 << 24,
};
inline int AHardwareBuffer_allocate(const AHardwareBuffer_Desc*, AHardwareBuffer**) { return -1; }
inline int AHardwareBuffer_sendHandleToUnixSocket(const AHardwareBuffer*, int) { return -1; }
inline void AHardwareBuffer_release(AHardwareBuffer*) {}
