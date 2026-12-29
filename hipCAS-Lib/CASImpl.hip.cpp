#include "CASImpl.hpp"
#include "FSR1.hpp"
#include "hip_utils.hpp"
#include <algorithm>
#include <climits>
#include <hip/hip_runtime.h>
#if defined(__HIP_PLATFORM_AMD__)
#include <hip/hip_ext.h>
#endif

namespace {
// AMD writes kernel timestamps into startEv and stopEv when non-null
template <class Kernel, class... Args>
void launchKernel(Kernel kernel, const dim3 gridSize, const dim3 blockSize, hipStream_t stream, [[maybe_unused]] hipEvent_t startEv, [[maybe_unused]] hipEvent_t stopEv, const Args... args) {
#if defined(__HIP_PLATFORM_AMD__)
    hipExtLaunchKernelGGL(kernel, gridSize, blockSize, 0, stream, startEv, stopEv, 0, args...);
#else
    kernel<<<gridSize, blockSize, 0, stream>>>(args...);
#endif
}

template <class Reader>
auto selectRcas(const int radius, const bool denoise) {
    if (radius <= 1)
        return denoise ? rcas_kernel<Reader, 1, true> : rcas_kernel<Reader, 1, false>;
    return denoise ? rcas_kernel<Reader, 0, true> : rcas_kernel<Reader, 0, false>;
}

// kernels index pixels with 32-bit int
bool isValidSize(const unsigned int cols, const unsigned int rows) { return cols > 0 && rows > 0 && static_cast<unsigned long long>(cols) * rows <= INT_MAX; }

// reuse similarly sized buffers to avoid hipFree/hipMalloc full-GPU sync
// shrink when new image is under a quarter of current capacity
bool canReuseBuffer(const size_t capacity, const size_t bytes) { return bytes <= capacity && bytes >= capacity / 4; }

template <class T, class Deleter>
void safeDestroy(T& resource, Deleter deleter) {
    if (resource) {
        (void)deleter(resource);
        resource = {};
    }
}
} // namespace

CASImpl::CASImpl()
    : deviceId(-1), stream(nullptr), startEvent(nullptr), stopEvent(nullptr), texObj(0), texArray(nullptr), inRows(0), inCols(0), easuBuffer(nullptr), easuCapacity(0), outputBuffer(nullptr),
      hostOutputBuffer(nullptr), outputCapacity(0) {}

CASImpl::~CASImpl() {
    if (deviceId >= 0) {
        if (hipSetDevice(deviceId) == hipSuccess) {
            if (stream)
                (void)hipStreamSynchronize(stream);
            destroyBuffers();
            destroyStreamAndEvents();
        }
    }
}

bool CASImpl::initStreamAndEvents(char* errBuf, const size_t errBufSize) {
    hipError_t err = hipStreamCreateWithFlags(&stream, hipStreamNonBlocking);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "hipStreamCreateWithFlags failed", err);
        return false;
    }
    err = hipEventCreate(&startEvent);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "hipEventCreate(start) failed", err);
        destroyStreamAndEvents();
        return false;
    }
    err = hipEventCreate(&stopEvent);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "hipEventCreate(stop) failed", err);
        destroyStreamAndEvents();
        return false;
    }
    return true;
}

void CASImpl::destroyStreamAndEvents() {
    safeDestroy(startEvent, hipEventDestroy);
    safeDestroy(stopEvent, hipEventDestroy);
    safeDestroy(stream, hipStreamDestroy);
}

void CASImpl::destroyBuffers() {
    safeDestroy(texObj, hipDestroyTextureObject);
    safeDestroy(texArray, hipFreeArray);
    safeDestroy(easuBuffer, hipFree);
    safeDestroy(outputBuffer, hipFree);
    safeDestroy(hostOutputBuffer, hipHostFree);
    inRows = inCols = 0;
    easuCapacity = outputCapacity = 0;
}

bool CASImpl::init(const int devId, char* errBuf, const size_t errBufSize) {
    int count = 0;
    hipError_t err = hipGetDeviceCount(&count);
    if (err != hipSuccess || count <= 0) {
        hip_utils::writeHipError(errBuf, errBufSize, "No compatible GPU devices found", err);
        return false;
    }
    if (devId < 0 || devId >= count) {
        hip_utils::writeError(errBuf, errBufSize, "Requested deviceId is out of range.");
        return false;
    }
    err = hipSetDevice(devId);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "hipSetDevice failed", err);
        return false;
    }
    deviceId = devId;
    if (!initStreamAndEvents(errBuf, errBufSize)) {
        deviceId = -1;
        return false;
    }
    return true;
}

bool CASImpl::ensureInputTexture(const unsigned int cols, const unsigned int rows, char* errBuf, const size_t errBufSize) {
    if (texObj != 0 && cols == inCols && rows == inRows)
        return true;

    safeDestroy(texObj, hipDestroyTextureObject);
    safeDestroy(texArray, hipFreeArray);
    inCols = inRows = 0;

    const hipError_t err = hip_utils::createTextureData(rows, cols, texObj, texArray);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "createTextureData failed", err);
        return false;
    }
    inCols = cols;
    inRows = rows;
    return true;
}

bool CASImpl::ensureOutputBuffers(const size_t bytes, char* errBuf, const size_t errBufSize) {
    if (canReuseBuffer(outputCapacity, bytes))
        return true;

    safeDestroy(outputBuffer, hipFree);
    safeDestroy(hostOutputBuffer, hipHostFree);
    outputCapacity = 0;

    hipError_t err = hipMalloc(&outputBuffer, bytes);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "hipMalloc(outputBuffer) failed", err);
        return false;
    }
    err = hipHostAlloc(&hostOutputBuffer, bytes, hipHostMallocDefault);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "hipHostAlloc(hostOutputBuffer) failed", err);
        safeDestroy(outputBuffer, hipFree);
        return false;
    }
    outputCapacity = bytes;
    return true;
}

bool CASImpl::ensureEasuBuffer(const size_t bytes, char* errBuf, const size_t errBufSize) {
    if (canReuseBuffer(easuCapacity, bytes))
        return true;

    safeDestroy(easuBuffer, hipFree);
    easuCapacity = 0;

    const hipError_t err = hipMalloc(&easuBuffer, bytes);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "hipMalloc(easuBuffer) failed", err);
        return false;
    }
    easuCapacity = bytes;
    return true;
}

bool CASImpl::supplyImage(const unsigned char* rgbaData, const unsigned int cols, const unsigned int rows, char* errBuf, const size_t errBufSize) {
    if (!rgbaData || !isValidSize(cols, rows)) {
        hip_utils::writeError(errBuf, errBufSize, "Invalid input image pointer or dimensions.");
        return false;
    }
    hipError_t err = hipSetDevice(deviceId);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "hipSetDevice failed", err);
        return false;
    }
    if (!ensureInputTexture(cols, rows, errBuf, errBufSize))
        return false;

    // sync before return to keep pageable rgbaData safe to free
    err = hip_utils::copyDataToHipArrayAsync(rgbaData, rows, cols, texArray, stream);
    if (err == hipSuccess)
        err = hipStreamSynchronize(stream);
    if (err != hipSuccess) {
        inCols = inRows = 0; // invalidate partial upload
        hip_utils::writeHipError(errBuf, errBufSize, "Input H2D copy failed", err);
        return false;
    }
    return true;
}

// AMD syncs per kernel when timing to keep Windows PAL/WDDM from coalescing timestamps
bool CASImpl::finishKernel(const char* name, [[maybe_unused]] float* gpuTimeMs, char* errBuf, const size_t errBufSize) {
    hipError_t err = hipGetLastError();
#if defined(__HIP_PLATFORM_AMD__)
    if (err == hipSuccess && gpuTimeMs) {
        err = hipStreamSynchronize(stream);
        (void)hipEventSynchronize(stopEvent);
        float elapsedMs = 0.0f;
        if (err == hipSuccess && hipEventElapsedTime(&elapsedMs, startEvent, stopEvent) == hipSuccess)
            *gpuTimeMs += std::max(0.0f, elapsedMs);
    }
#endif
    if (err != hipSuccess)
        hip_utils::writeHipError(errBuf, errBufSize, name, err);
    return err == hipSuccess;
}

const unsigned char* CASImpl::processImage(const CASParams& params, float* outGpuTimeMs, char* errBuf, const size_t errBufSize) {
    if (inCols == 0 || inRows == 0 || texObj == 0) {
        hip_utils::writeError(errBuf, errBufSize, "No input image supplied.");
        return nullptr;
    }
    const unsigned int outC = params.outCols ? params.outCols : inCols;
    const unsigned int outR = params.outRows ? params.outRows : inRows;
    if (!isValidSize(outC, outR)) {
        hip_utils::writeError(errBuf, errBufSize, "The output image is too large.");
        return nullptr;
    }
    const int radius = std::clamp(params.radius, 1, 4);
    const float sharpness = std::clamp(params.sharpness, 0.0f, 1.0f);
    const bool denoise = (params.denoise != 0);
    const bool upscale = (outC != inCols || outR != inRows);
    const bool sharpen = !upscale || sharpness > 0.0f; // skip RCAS when upscaling with zero sharpness

    hipError_t err = hipSetDevice(deviceId);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "hipSetDevice failed", err);
        return nullptr;
    }
    const size_t outBytes = static_cast<size_t>(outC) * outR * sizeof(uchar4);
    if (!ensureOutputBuffers(outBytes, errBuf, errBufSize))
        return nullptr;
    if (upscale && sharpen && !ensureEasuBuffer(static_cast<size_t>(outC) * outR * sizeof(uint2), errBuf, errBufSize))
        return nullptr;

    // clear any sticky error from a previous failed call
    (void)hipGetLastError();

    const dim3 outGrid = hip_utils::gridSizeCalculate(blockSize, outR, outC);
    const TexReader texReader{texObj};
    const hipEvent_t startEv = outGpuTimeMs ? startEvent : nullptr;
    const hipEvent_t stopEv = outGpuTimeMs ? stopEvent : nullptr;
    if (outGpuTimeMs)
        *outGpuTimeMs = 0.0f;
#if defined(__HIP_PLATFORM_NVIDIA__)
    if (outGpuTimeMs)
        (void)hipEventRecord(startEvent, stream);
#endif

    if (upscale) {
        const float scaleX = static_cast<float>(inCols) / static_cast<float>(outC);
        const float scaleY = static_cast<float>(inRows) / static_cast<float>(outR);
        const float offsetX = 0.5f * scaleX - 0.5f;
        const float offsetY = 0.5f * scaleY - 0.5f;
        if (sharpen)
            launchKernel(easu_kernel<TexReader, uint2>, outGrid, blockSize, stream, startEv, stopEv, texReader, scaleX, scaleY, offsetX, offsetY, easuBuffer, outC, outR);
        else
            launchKernel(easu_kernel<TexReader, uchar4>, outGrid, blockSize, stream, startEv, stopEv, texReader, scaleX, scaleY, offsetX, offsetY, outputBuffer, outC, outR);
        if (!finishKernel("EASU kernel failed", outGpuTimeMs, errBuf, errBufSize))
            return nullptr;
    }
    if (sharpen) {
        if (upscale) {
            const HalfReader easuReader{easuBuffer, static_cast<int>(outC), static_cast<int>(outR)};
            launchKernel(selectRcas<HalfReader>(radius, denoise), outGrid, blockSize, stream, startEv, stopEv, easuReader, sharpness, radius, outputBuffer, outC, outR);
        } else {
            launchKernel(selectRcas<TexReader>(radius, denoise), outGrid, blockSize, stream, startEv, stopEv, texReader, sharpness, radius, outputBuffer, outC, outR);
        }
        if (!finishKernel("RCAS kernel failed", outGpuTimeMs, errBuf, errBufSize))
            return nullptr;
    }

#if defined(__HIP_PLATFORM_NVIDIA__)
    if (outGpuTimeMs)
        (void)hipEventRecord(stopEvent, stream);
#endif
    err = hipMemcpyAsync(hostOutputBuffer, outputBuffer, outBytes, hipMemcpyDeviceToHost, stream);
    if (err == hipSuccess)
        err = hipStreamSynchronize(stream);
    if (err != hipSuccess) {
        hip_utils::writeHipError(errBuf, errBufSize, "Output D2H copy failed", err);
        return nullptr;
    }
#if defined(__HIP_PLATFORM_NVIDIA__)
    float elapsedMs = 0.0f;
    if (outGpuTimeMs && hipEventElapsedTime(&elapsedMs, startEvent, stopEvent) == hipSuccess)
        *outGpuTimeMs = std::max(0.0f, elapsedMs);
#endif
    return hostOutputBuffer;
}
