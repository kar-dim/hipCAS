#include "CASImpl.hpp"
#include "hip_utils.hpp"
#include "include/CASLibWrapper.h"
#include <cstdio>
#include <cstring>
#include <hip/hip_runtime.h>
#include <new>

extern "C" {

CAS_API const char* CAS_getBackendName(void) {
#if defined(__HIP_PLATFORM_AMD__)
    return "AMD HIP";
#else
    return "NVIDIA CUDA";
#endif
}

CAS_API int CAS_getDeviceCount(void) {
    int count = 0;
    if (hipGetDeviceCount(&count) != hipSuccess || count < 0)
        return 0;
    return count;
}

CAS_API int CAS_getDeviceInfo(const int deviceId, CASDeviceInfo* outInfo) {
    if (!outInfo)
        return 0;
    int count = 0;
    if (hipGetDeviceCount(&count) != hipSuccess || deviceId < 0 || deviceId >= count)
        return 0;

    hipDeviceProp_t prop{};
    if (hipGetDeviceProperties(&prop, deviceId) != hipSuccess)
        return 0;

    std::memset(outInfo, 0, sizeof(*outInfo));
    outInfo->deviceId = deviceId;
    std::snprintf(outInfo->name, sizeof(outInfo->name), "%s", prop.name);
#if defined(__HIP_PLATFORM_AMD__)
    std::snprintf(outInfo->archName, sizeof(outInfo->archName), "%s", prop.gcnArchName);
#else
    std::snprintf(outInfo->archName, sizeof(outInfo->archName), "sm_%d%d", prop.major, prop.minor);
#endif
    outInfo->totalGlobalMemBytes = prop.totalGlobalMem;
    outInfo->computeUnits = prop.multiProcessorCount;
    return 1;
}

CAS_API size_t CAS_getFreeMemory(const int deviceId) {
    size_t freeBytes = 0;
    size_t totalBytes = 0;
    if (hipSetDevice(deviceId) != hipSuccess || hipMemGetInfo(&freeBytes, &totalBytes) != hipSuccess)
        return 0;
    return freeBytes;
}

CAS_API void* CAS_createContext(const int deviceId, char* errBuf, const size_t errBufSize) {
    CASImpl* ctx = new (std::nothrow) CASImpl();
    if (!ctx) {
        hip_utils::writeError(errBuf, errBufSize, "Host allocation failed for CASImpl.");
        return nullptr;
    }
    if (!ctx->init(deviceId, errBuf, errBufSize)) {
        delete ctx;
        return nullptr;
    }
    return ctx;
}

CAS_API int CAS_supplyImage(void* ctx, const unsigned char* rgbaData, const unsigned int cols, const unsigned int rows, char* errBuf, const size_t errBufSize) {
    if (!ctx) {
        hip_utils::writeError(errBuf, errBufSize, "Context is null.");
        return 0;
    }
    return static_cast<CASImpl*>(ctx)->supplyImage(rgbaData, cols, rows, errBuf, errBufSize) ? 1 : 0;
}

CAS_API const unsigned char* CAS_processImage(void* ctx, const CASParams* params, float* outGpuTimeMs, char* errBuf, const size_t errBufSize) {
    if (!ctx || !params) {
        hip_utils::writeError(errBuf, errBufSize, "Context or params is null.");
        return nullptr;
    }
    return static_cast<CASImpl*>(ctx)->processImage(*params, outGpuTimeMs, errBuf, errBufSize);
}

CAS_API void CAS_destroyContext(void* ctx) { delete static_cast<CASImpl*>(ctx); }
}
