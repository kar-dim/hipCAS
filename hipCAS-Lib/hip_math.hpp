#pragma once
#include "hip/hip_runtime.h"
#include <cstring>
#include <hip/hip_fp16.h>

template <class T>
inline __device__ T loadGlobalReadOnly(const T* __restrict__ ptr, const int idx) {
#if defined(__HIP_PLATFORM_NVIDIA__)
    return __ldg(&ptr[idx]);
#else
    return ptr[idx];
#endif
}

inline __device__ float saturatef(const float x) { return fminf(fmaxf(x, 0.0f), 1.0f); }

inline __device__ float fmin3(const float a, const float b, const float c) { return fminf(fminf(a, b), c); }

inline __device__ float fmax3(const float a, const float b, const float c) { return fmaxf(fmaxf(a, b), c); }

inline __device__ unsigned char floatToUchar(const float value) { return static_cast<unsigned char>(saturatef(value) * 255.0f + 0.5f); }

inline __device__ uchar4 float4ToUchar4(const float r, const float g, const float b, const float a) { return make_uchar4(floatToUchar(r), floatToUchar(g), floatToUchar(b), floatToUchar(a)); }

inline __device__ uchar4 float3AlphaToUchar4(const float r, const float g, const float b, const unsigned char a) { return make_uchar4(floatToUchar(r), floatToUchar(g), floatToUchar(b), a); }

// half4 storage between EASU and RCAS avoids 8-bit rounding amplified by RCAS
// packed as uint2 for one 8-byte load/store per pixel
inline __device__ uint2 packHalf4(const float r, const float g, const float b, const float a) {
    const __half2 rg = __floats2half2_rn(r, g);
    const __half2 ba = __floats2half2_rn(b, a);
    unsigned int lo, hi;
    memcpy(&lo, &rg, sizeof(lo));
    memcpy(&hi, &ba, sizeof(hi));
    return make_uint2(lo, hi);
}

inline __device__ float4 unpackHalf4(const uint2 p) {
    const unsigned int lo = p.x, hi = p.y;
    __half2 rg, ba;
    memcpy(&rg, &lo, sizeof(rg));
    memcpy(&ba, &hi, sizeof(ba));
    return make_float4(__low2float(rg), __high2float(rg), __low2float(ba), __high2float(ba));
}
