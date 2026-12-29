#pragma once
#include "include/CASLibWrapper.h"
#include <cstddef>
#include <hip/hip_runtime.h>

// per-context FSR 1.0 GPU pipeline with own stream and buffers, not thread-safe
class CASImpl {
  private:
    int deviceId;
    hipStream_t stream;
    hipEvent_t startEvent;
    hipEvent_t stopEvent;

    hipTextureObject_t texObj;
    hipArray_t texArray;
    unsigned int inRows;
    unsigned int inCols;

    // half4 EASU output, allocated only when upscaling with sharpening
    uint2* easuBuffer;
    size_t easuCapacity;

    uchar4* outputBuffer;
    unsigned char* hostOutputBuffer;
    size_t outputCapacity;

    const dim3 blockSize{16, 16};

    bool initStreamAndEvents(char* errBuf, size_t errBufSize);
    void destroyStreamAndEvents();
    void destroyBuffers();
    bool ensureInputTexture(unsigned int cols, unsigned int rows, char* errBuf, size_t errBufSize);
    bool ensureOutputBuffers(size_t bytes, char* errBuf, size_t errBufSize);
    bool ensureEasuBuffer(size_t bytes, char* errBuf, size_t errBufSize);
    bool finishKernel(const char* name, float* gpuTimeMs, char* errBuf, size_t errBufSize);

  public:
    CASImpl();
    ~CASImpl();

    CASImpl(const CASImpl&) = delete;
    CASImpl(CASImpl&&) noexcept = delete;
    CASImpl& operator=(const CASImpl&) = delete;
    CASImpl& operator=(CASImpl&&) noexcept = delete;

    bool init(int devId, char* errBuf, size_t errBufSize);
    bool supplyImage(const unsigned char* rgbaData, unsigned int cols, unsigned int rows, char* errBuf, size_t errBufSize);
    const unsigned char* processImage(const CASParams& params, float* outGpuTimeMs, char* errBuf, size_t errBufSize);
};
