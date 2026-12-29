#pragma once

#include "BackendManager.h"
#include "GpuContextPool.h"
#include "ImageProcessing.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <QObject>
#include <QString>
#include <thread>
#include <vector>

struct BatchFile {
    QString inputPath;
    QString outputPath;
};

struct BatchResult {
    int total = 0;
    int succeeded = 0;
    int failed = 0; // remaining files skipped on cancel or fatal error
    bool cancelled = false;
    double seconds = 0.0;
    QString error; // fatal stop reason, empty on normal finish
    std::vector<int> imagesPerGpu;
};

// caps concurrent in-flight image memory
class MemoryBudget {
  public:
    explicit MemoryBudget(const size_t limit) : m_limit(limit) {}
    void acquire(size_t bytes); // blocks until budget fits, always allows first image
    void release(size_t bytes);

  private:
    const size_t m_limit;
    size_t m_used = 0;
    std::mutex m_mutex;
    std::condition_variable m_released;
};

class BatchRunner : public QObject {
    Q_OBJECT

  public:
    BatchRunner(const BackendManager& manager, const std::vector<GpuTarget>& gpus, const FilterSettings& settings, int lossyQuality, std::vector<BatchFile> files, QObject* parent = nullptr);
    ~BatchRunner() override; // cancels and joins worker threads

    int workerCount() const { return m_workerCount; }
    void start();
    void cancel();

  signals:
    // emitted from worker threads
    void fileFinished(const QString& message);
    void finished(const BatchResult& result);

  private:
    enum class FileStatus { Succeeded, Failed, Skipped };

    void runWorker();
    void workerDone();
    FileStatus processFile(const BatchFile& file, QString& message);
    QImage filterOnGpu(const QImage& image, size_t& gpuIndex, float& gpuTimeMs, QString& error);

    const std::vector<GpuTarget> m_gpus;
    const FilterSettings m_settings;
    const int m_lossyQuality;
    const std::vector<BatchFile> m_files;
    const int m_workerCount;

    std::unique_ptr<GpuContextPool> m_pool;
    MemoryBudget m_hostMemory;
    std::atomic<bool> m_cancelled{false};
    std::atomic<bool> m_stopped{false}; // set when no usable GPU remains
    std::atomic<size_t> m_nextFile{0};
    std::atomic<int> m_activeWorkers{0};

    std::mutex m_resultMutex;
    BatchResult m_result;
    std::chrono::steady_clock::time_point m_startTime;
    std::vector<std::jthread> m_workers;
};
