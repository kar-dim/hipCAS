#include "BackendManager.h"
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <utility>

namespace {
template <class Function>
bool resolve(const HMODULE module, const char* name, Function& function) {
    function = reinterpret_cast<Function>(GetProcAddress(module, name));
    return function != nullptr;
}

void setError(QString* outError, const QString& message) {
    if (outError)
        *outError = message;
}
} // namespace

BackendManager::~BackendManager() {
    for (auto& b : m_backends) {
        if (b.module) {
            FreeLibrary(b.module);
            b.module = nullptr;
        }
    }
}

bool BackendManager::tryLoadDll(const QString& dllPath) {
    if (!QFileInfo::exists(dllPath))
        return false;

    const std::wstring wPath = QDir::toNativeSeparators(dllPath).toStdWString();
    HMODULE mod = LoadLibraryExW(wPath.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!mod) {
        const DWORD errorCode = GetLastError();
        m_warnings.push_back(QString("Could not load %1 (Win32 error %2).").arg(QFileInfo(dllPath).fileName()).arg(errorCode));
        return false;
    }

    BackendApi api;
    api.module = mod;
    const bool complete = resolve(mod, "CAS_getBackendName", api.getBackendName) && resolve(mod, "CAS_getDeviceCount", api.getDeviceCount) && resolve(mod, "CAS_getDeviceInfo", api.getDeviceInfo) &&
                          resolve(mod, "CAS_getFreeMemory", api.getFreeMemory) && resolve(mod, "CAS_createContext", api.createContext) && resolve(mod, "CAS_supplyImage", api.supplyImage) &&
                          resolve(mod, "CAS_processImage", api.processImage) && resolve(mod, "CAS_destroyContext", api.destroyContext);
    if (!complete) {
        m_warnings.push_back(QString("%1 is from another version of hipCAS, rebuild it.").arg(QFileInfo(dllPath).fileName()));
        FreeLibrary(mod);
        return false;
    }

    api.name = QString::fromUtf8(api.getBackendName());
    const int devCount = api.getDeviceCount();
    if (devCount <= 0) {
        FreeLibrary(mod);
        return false;
    }

    const int backendIdx = static_cast<int>(m_backends.size());
    m_backends.push_back(api);

    for (int d = 0; d < devCount; ++d) {
        CASDeviceInfo info{};
        if (!api.getDeviceInfo(d, &info))
            continue;
        GpuTarget target;
        target.backendIndex = backendIdx;
        target.localDeviceId = d;
        target.backendName = api.name;
        target.deviceName = QString::fromUtf8(info.name);
        target.totalGlobalMemBytes = info.totalGlobalMemBytes;
        target.computeUnits = info.computeUnits;
        const double vramGb = static_cast<double>(info.totalGlobalMemBytes) / (1024.0 * 1024.0 * 1024.0);
        target.displayLabel = QString("[%1] %2 (%3 GB)").arg(target.backendName, target.deviceName).arg(vramGb, 0, 'f', 1);
        m_devices.push_back(std::move(target));
    }
    return true;
}

void BackendManager::loadBackends(const QString& appDir) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);

    const QString hipPath = QProcessEnvironment::systemEnvironment().value("HIP_PATH");
    if (!hipPath.isEmpty()) {
        const QString hipBin = QDir::toNativeSeparators(QDir(hipPath).filePath("bin"));
        if (QDir(hipBin).exists())
            AddDllDirectory(hipBin.toStdWString().c_str());
    }

    const QDir dir(appDir);
    tryLoadDll(dir.filePath("hipCAS-CUDA.dll"));
    tryLoadDll(dir.filePath("hipCAS-AMD.dll"));
}

const BackendApi* BackendManager::backend(const int index) const {
    if (index < 0 || index >= static_cast<int>(m_backends.size()))
        return nullptr;
    return &m_backends[index];
}

size_t BackendManager::freeMemory(const GpuTarget& target) const {
    const BackendApi* api = backend(target.backendIndex);
    return api ? api->getFreeMemory(target.localDeviceId) : 0;
}

ScopedCasContext::~ScopedCasContext() { reset(); }

ScopedCasContext::ScopedCasContext(ScopedCasContext&& other) noexcept { *this = std::move(other); }

ScopedCasContext& ScopedCasContext::operator=(ScopedCasContext&& other) noexcept {
    if (this != &other) {
        reset();
        m_api = std::exchange(other.m_api, nullptr);
        m_handle = std::exchange(other.m_handle, nullptr);
        m_target = std::exchange(other.m_target, {});
    }
    return *this;
}

void ScopedCasContext::reset() {
    if (m_handle)
        m_api->destroyContext(m_handle);
    m_api = nullptr;
    m_handle = nullptr;
    m_target = {};
}

bool ScopedCasContext::initializeFor(const BackendManager& manager, const GpuTarget& target, QString* outError) {
    const BackendApi* newApi = manager.backend(target.backendIndex);
    if (!newApi) {
        setError(outError, QString("Backend plugin not loaded for %1.").arg(target.displayLabel));
        return false;
    }

    char errBuf[512] = {};
    void* newHandle = newApi->createContext(target.localDeviceId, errBuf, sizeof(errBuf));
    if (!newHandle) {
        setError(outError, QString::fromUtf8(errBuf));
        return false;
    }
    reset();
    m_api = newApi;
    m_handle = newHandle;
    m_target = target;
    return true;
}

bool ScopedCasContext::supplyImage(const unsigned char* rgbaData, const unsigned int cols, const unsigned int rows, QString* outError) {
    if (!isValid()) {
        setError(outError, "GPU context is not initialized.");
        return false;
    }
    char errBuf[512] = {};
    if (!m_api->supplyImage(m_handle, rgbaData, cols, rows, errBuf, sizeof(errBuf))) {
        setError(outError, QString::fromUtf8(errBuf));
        return false;
    }
    return true;
}

const unsigned char* ScopedCasContext::processImage(const CASParams& params, float* outGpuTimeMs, QString* outError) {
    if (!isValid()) {
        setError(outError, "GPU context is not initialized.");
        return nullptr;
    }
    char errBuf[512] = {};
    const unsigned char* ptr = m_api->processImage(m_handle, &params, outGpuTimeMs, errBuf, sizeof(errBuf));
    if (!ptr)
        setError(outError, QString::fromUtf8(errBuf));
    return ptr;
}
