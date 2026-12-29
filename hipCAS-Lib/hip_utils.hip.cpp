#include "hip_utils.hpp"
#include <cstdio>
#include <cstring>
#include <hip/hip_runtime.h>

namespace hip_utils {

dim3 gridSizeCalculate(const dim3 blockSize, const unsigned int rows, const unsigned int cols) { return dim3((cols + blockSize.x - 1u) / blockSize.x, (rows + blockSize.y - 1u) / blockSize.y); }

namespace {
hipTextureDesc createTextureDescriptor() {
    hipTextureDesc texDesc{};
    texDesc.addressMode[0] = hipAddressModeClamp;
    texDesc.addressMode[1] = hipAddressModeClamp;
    texDesc.sRGB = 0; // FSR 1.0 operates directly in perceptual sRGB
    texDesc.filterMode = hipFilterModePoint;
    texDesc.readMode = hipReadModeNormalizedFloat;
    texDesc.normalizedCoords = 0;
    return texDesc;
}
} // namespace

hipError_t createTextureData(const unsigned int rows, const unsigned int cols, hipTextureObject_t& outTexObj, hipArray_t& outArray) {
    outTexObj = 0;
    outArray = nullptr;

    const auto channelDescriptor = hipCreateChannelDesc<uchar4>();
    hipError_t err = hipMallocArray(&outArray, &channelDescriptor, cols, rows, hipArrayDefault);
    if (err != hipSuccess)
        return err;

    hipResourceDesc resDesc{};
    resDesc.resType = hipResourceTypeArray;
    resDesc.res.array.array = outArray;

    const hipTextureDesc texDesc = createTextureDescriptor();
    err = hipCreateTextureObject(&outTexObj, &resDesc, &texDesc, nullptr);
    if (err != hipSuccess) {
        (void)hipFreeArray(outArray);
        outArray = nullptr;
        outTexObj = 0;
        return err;
    }
    return hipSuccess;
}

hipError_t copyDataToHipArrayAsync(const unsigned char* data, const unsigned int rows, const unsigned int cols, hipArray_t hipArray, hipStream_t stream) {
    const size_t widthBytes = static_cast<size_t>(cols) * sizeof(uchar4);
    return hipMemcpy2DToArrayAsync(hipArray, 0, 0, data, widthBytes, widthBytes, rows, hipMemcpyHostToDevice, stream);
}

void writeError(char* errBuf, const size_t errBufSize, const char* msg) {
    if (!errBuf || errBufSize == 0)
        return;
    std::snprintf(errBuf, errBufSize, "%s", msg ? msg : "Unknown error");
}

void writeHipError(char* errBuf, const size_t errBufSize, const char* context, const hipError_t err) {
    if (!errBuf || errBufSize == 0)
        return;
    std::snprintf(errBuf, errBufSize, "%s: %s (%d)", context, hipGetErrorString(err), static_cast<int>(err));
}

} // namespace hip_utils
