#pragma once
#include <stddef.h>

#ifdef __HIP_DEVICE_COMPILE__
#define CAS_API
#elif defined(CAS_DYNAMIC_LOAD)
#define CAS_API
#elif defined(CAS_EXPORT)
#define CAS_API __declspec(dllexport)
#else
#define CAS_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CASDeviceInfo {
    int deviceId;
    char name[256];
    char archName[64];
    size_t totalGlobalMemBytes;
    int computeUnits;
} CASDeviceInfo;

typedef struct CASParams {
    float sharpness;      // 0.0 to 1.0, 1.0 is FSR 1.0 max
    int radius;           // 1 to 4 px, 1 is standard 5-tap RCAS
    int denoise;          // 0 or 1, enables FSR_RCAS_DENOISE
    unsigned int outCols; // output width, 0 keeps input (different size runs EASU)
    unsigned int outRows; // output height, 0 keeps input height
} CASParams;

CAS_API const char* CAS_getBackendName(void);

// 0 on error or no devices
CAS_API int CAS_getDeviceCount(void);

// returns 1 on success, 0 on failure
CAS_API int CAS_getDeviceInfo(int deviceId, CASDeviceInfo* outInfo);

// free VRAM in bytes, 0 on error
CAS_API size_t CAS_getFreeMemory(int deviceId);

// dedicated stream and buffers on deviceId, one thread per context at a time
// returns nullptr on failure and writes error to errBuf if non-null
CAS_API void* CAS_createContext(int deviceId, char* errBuf, size_t errBufSize);

// upload RGBA8888 sRGB input image, returns 1 on success, 0 on failure
// drops previous input on failure
CAS_API int CAS_supplyImage(void* ctx, const unsigned char* rgbaData, unsigned int cols, unsigned int rows, char* errBuf, size_t errBufSize);

// run RCAS or EASU + RCAS, returns context-owned RGBA8888 sRGB buffer or nullptr
// buffer valid until next CAS_processImage or CAS_destroyContext, outGpuTimeMs optional
CAS_API const unsigned char* CAS_processImage(void* ctx, const CASParams* params, float* outGpuTimeMs, char* errBuf, size_t errBufSize);

// safe to pass nullptr
CAS_API void CAS_destroyContext(void* ctx);

#ifdef __cplusplus
}
#endif
