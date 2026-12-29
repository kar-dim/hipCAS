#pragma once
#include <hip/hip_runtime.h>
#include <cstddef>

namespace hip_utils {
dim3 gridSizeCalculate(dim3 blockSize, unsigned int rows, unsigned int cols);
hipError_t createTextureData(unsigned int rows, unsigned int cols, hipTextureObject_t& outTexObj, hipArray_t& outArray);
hipError_t copyDataToHipArrayAsync(const unsigned char* data, unsigned int rows, unsigned int cols, hipArray_t hipArray, hipStream_t stream);
void writeError(char* errBuf, size_t errBufSize, const char* msg);
void writeHipError(char* errBuf, size_t errBufSize, const char* context, hipError_t err);
} // namespace hip_utils
