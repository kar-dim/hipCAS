#include "BatchRunner.h"
#include <algorithm>
#include <exception>
#include <QFileInfo>
#include <QImageReader>
#include <system_error>
#include <utility>

namespace {
constexpr size_t kBytesPerPixel = 4;

// reserve 2 CPU threads for UI and drivers
int workerCountFor(const size_t fileCount) {
    const int workers = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 2, 2, 32);
    return static_cast<int>(std::min(fileCount, static_cast<size_t>(workers)));
}

size_t hostMemoryLimit() {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    const size_t available = GlobalMemoryStatusEx(&status) ? static_cast<size_t>(status.ullAvailPhys) : size_t{4} << 30;
    return available / 10 * 6;
}

size_t pixelCount(const QSize& size) { return size.isValid() ? static_cast<size_t>(size.width()) * static_cast<size_t>(size.height()) : 0; }

class MemoryReservation {
  public:
    MemoryReservation(MemoryBudget& budget, const size_t bytes) : m_budget(budget), m_bytes(bytes) { m_budget.acquire(m_bytes); }
    ~MemoryReservation() { m_budget.release(m_bytes); }
    MemoryReservation(const MemoryReservation&) = delete;
    MemoryReservation& operator=(const MemoryReservation&) = delete;

  private:
    MemoryBudget& m_budget;
    const size_t m_bytes;
};
} // namespace

void MemoryBudget::acquire(const size_t bytes) {
    std::unique_lock lock(m_mutex);
    m_released.wait(lock, [&]() { return m_used == 0 || (m_used <= m_limit && bytes <= m_limit - m_used); });
    m_used += bytes;
}

void MemoryBudget::release(const size_t bytes) {
    {
        const std::lock_guard lock(m_mutex);
        m_used -= bytes;
    }
    m_released.notify_all();
}

BatchRunner::BatchRunner(const BackendManager& manager, const std::vector<GpuTarget>& gpus, const FilterSettings& settings, const int lossyQuality, std::vector<BatchFile> files, QObject* parent)
    : QObject(parent), m_gpus(gpus), m_settings(settings), m_lossyQuality(lossyQuality), m_files(std::move(files)), m_workerCount(workerCountFor(m_files.size())),
      m_pool(std::make_unique<GpuContextPool>(manager, gpus)), m_hostMemory(hostMemoryLimit()) {
    m_result.total = static_cast<int>(m_files.size());
    m_result.imagesPerGpu.resize(gpus.size());
}

BatchRunner::~BatchRunner() {
    cancel();
    m_workers.clear();
}

void BatchRunner::start() {
    m_startTime = std::chrono::steady_clock::now();
    m_workers.reserve(static_cast<size_t>(m_workerCount));
    m_activeWorkers = 1; // pin count during spawn to prevent early finished signal
    try {
        for (int i = 0; i < m_workerCount; ++i) {
            ++m_activeWorkers;
            m_workers.emplace_back([this]() { runWorker(); });
        }
    } catch (const std::system_error& e) {
        --m_activeWorkers; // remaining started workers handle all files
        if (m_workers.empty()) {
            const std::lock_guard lock(m_resultMutex);
            m_result.error = QString("Could not start a thread: %1").arg(e.what());
        }
    }
    workerDone();
}

void BatchRunner::cancel() {
    m_cancelled = true;
    // pool is freed by last finishing worker
    const std::lock_guard lock(m_resultMutex);
    if (m_pool)
        m_pool->cancel();
}

void BatchRunner::runWorker() {
    while (!m_cancelled && !m_stopped) {
        const size_t index = m_nextFile.fetch_add(1);
        if (index >= m_files.size())
            break;

        QString message;
        FileStatus status = FileStatus::Failed;
        try {
            status = processFile(m_files[index], message);
        } catch (const std::exception& e) { message = "[FAIL] " + QFileInfo(m_files[index].inputPath).fileName() + ": " + e.what(); }
        if (status == FileStatus::Skipped)
            break;
        {
            const std::lock_guard lock(m_resultMutex);
            ++(status == FileStatus::Succeeded ? m_result.succeeded : m_result.failed);
        }
        emit fileFinished(message);
    }
    workerDone();
}

void BatchRunner::workerDone() {
    if (--m_activeWorkers > 0)
        return;
    BatchResult result;
    {
        const std::lock_guard lock(m_resultMutex);
        m_pool.reset();
        m_result.cancelled = m_cancelled;
        m_result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_startTime).count();
        result = m_result;
    }
    emit finished(result);
}

BatchRunner::FileStatus BatchRunner::processFile(const BatchFile& file, QString& message) {
    const QString name = QFileInfo(file.inputPath).fileName();
    auto fail = [&](const QString& reason) {
        message = "[FAIL] " + name + ": " + reason;
        return FileStatus::Failed;
    };

    // reserve input plus two outputs (context buffer and encoder copy)
    const QSize headerSize = QImageReader(file.inputPath).size();
    const size_t outputPixels = headerSize.isValid() ? pixelCount(m_settings.outputSize(headerSize)) : 0;
    const MemoryReservation reservation(m_hostMemory, (pixelCount(headerSize) + 2 * outputPixels) * kBytesPerPixel);
    if (m_cancelled || m_stopped)
        return FileStatus::Skipped;

    QString error;
    LoadedImage loaded = ImageProcessing::load(file.inputPath, error);
    if (loaded.image.isNull())
        return fail(error);
    const QSize inSize = loaded.image.size();

    QImage output;
    size_t gpuIndex = 0;
    float gpuTimeMs = 0.0f;
    const bool useGpu = m_settings.changesImage(inSize);
    if (useGpu) {
        output = filterOnGpu(loaded.image, gpuIndex, gpuTimeMs, error);
        if (output.isNull())
            return error.isEmpty() ? FileStatus::Skipped : fail(error);
        loaded.image = QImage();
    } else {
        output = std::move(loaded.image);
    }

    if (!ImageProcessing::save(output, loaded.hasAlpha, file.outputPath, m_lossyQuality, error))
        return fail("could not save: " + error);

    message =
        QString("[OK] %1x%2 -> %3x%4, GPU %5 ms: ").arg(inSize.width()).arg(inSize.height()).arg(output.width()).arg(output.height()).arg(gpuTimeMs, 0, 'f', 2) + QFileInfo(file.outputPath).fileName();
    if (useGpu) {
        if (m_gpus.size() > 1)
            message += " [" + m_gpus[gpuIndex].deviceName + "]";
        const std::lock_guard lock(m_resultMutex);
        ++m_result.imagesPerGpu[gpuIndex];
    }
    return FileStatus::Succeeded;
}

// returns null on failure, leaves error empty on cancel
QImage BatchRunner::filterOnGpu(const QImage& image, size_t& gpuIndex, float& gpuTimeMs, QString& error) {
    // VRAM for input, output and 8-byte/px EASU buffer when upscaling
    const size_t outputPixels = pixelCount(m_settings.outputSize(image.size()));
    const size_t gpuBytes = (pixelCount(image.size()) + (m_settings.upscaleFactor > 1.0 ? 3 : 1) * outputPixels) * kBytesPerPixel;

    // on failure retry once per GPU in exclusive mode
    std::vector<size_t> failedGpus;
    for (bool exclusive = false;; exclusive = true) {
        GpuContextPool::Lease lease = m_pool->acquire(gpuBytes, exclusive, failedGpus);
        if (!lease) {
            if (m_cancelled) {
                error.clear();
            } else if (failedGpus.empty()) {
                m_stopped = true;
                error = m_pool->error();
                const std::lock_guard lock(m_resultMutex);
                m_result.error = error;
            }
            return {}; // keep last GPU error when all GPUs exhausted
        }
        error.clear();
        gpuIndex = lease.gpuIndex();
        QImage output = ImageProcessing::applyFilter(lease.context(), image, true, m_settings, gpuTimeMs, error);
        if (!output.isNull())
            return output;
        lease.setFailed();
        if (exclusive)
            failedGpus.push_back(gpuIndex);
    }
}
