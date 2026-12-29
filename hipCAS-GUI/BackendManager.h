#pragma once

#include "CASLibWrapper.h"
#include <cstddef>
#include <QString>
#include <QStringList>
#include <vector>

#include <windows.h>

struct BackendApi {
    HMODULE module = nullptr;
    QString name;

    decltype(&CAS_getBackendName) getBackendName = nullptr;
    decltype(&CAS_getDeviceCount) getDeviceCount = nullptr;
    decltype(&CAS_getDeviceInfo) getDeviceInfo = nullptr;
    decltype(&CAS_getFreeMemory) getFreeMemory = nullptr;
    decltype(&CAS_createContext) createContext = nullptr;
    decltype(&CAS_supplyImage) supplyImage = nullptr;
    decltype(&CAS_processImage) processImage = nullptr;
    decltype(&CAS_destroyContext) destroyContext = nullptr;
};

struct GpuTarget {
    int backendIndex = -1;
    int localDeviceId = -1;
    QString backendName;
    QString deviceName;
    size_t totalGlobalMemBytes = 0;
    int computeUnits = 0;
    QString displayLabel;
};

class BackendManager {
  public:
    BackendManager() = default;
    ~BackendManager();

    BackendManager(const BackendManager&) = delete;
    BackendManager& operator=(const BackendManager&) = delete;

    void loadBackends(const QString& appDir);

    const std::vector<GpuTarget>& devices() const { return m_devices; }
    const BackendApi* backend(int index) const;
    const QStringList& loadWarnings() const { return m_warnings; }

    // free VRAM in bytes, 0 if unknown
    size_t freeMemory(const GpuTarget& target) const;

  private:
    bool tryLoadDll(const QString& dllPath);

    std::vector<BackendApi> m_backends;
    std::vector<GpuTarget> m_devices;
    QStringList m_warnings;
};

class ScopedCasContext {
  public:
    ScopedCasContext() = default;
    ~ScopedCasContext();

    ScopedCasContext(const ScopedCasContext&) = delete;
    ScopedCasContext& operator=(const ScopedCasContext&) = delete;
    ScopedCasContext(ScopedCasContext&& other) noexcept;
    ScopedCasContext& operator=(ScopedCasContext&& other) noexcept;

    // keeps existing context intact if creation fails
    bool initializeFor(const BackendManager& manager, const GpuTarget& target, QString* outError = nullptr);
    void reset();

    bool isValid() const { return m_handle != nullptr; }
    const GpuTarget& target() const { return m_target; }

    bool supplyImage(const unsigned char* rgbaData, unsigned int cols, unsigned int rows, QString* outError = nullptr);
    const unsigned char* processImage(const CASParams& params, float* outGpuTimeMs, QString* outError = nullptr);

  private:
    const BackendApi* m_api = nullptr;
    void* m_handle = nullptr;
    GpuTarget m_target;
};
