#pragma once

#include "BackendManager.h"
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <QString>
#include <vector>

// shared pool of GPU contexts borrowed only during GPU filtering
class GpuContextPool {
    struct Slot {
        ScopedCasContext context;
        size_t bytes = 0; // estimated VRAM held by context
        std::chrono::steady_clock::time_point startTime;
        size_t busyAtStart = 0; // active slots on this GPU at lease start
        size_t startBytes = 0;
        bool created = false;
        bool usable = true; // false if context creation failed
        bool busy = false;
        bool warm = false; // skip timing on first image due to buffer allocation
    };
    struct Gpu {
        GpuTarget target;
        size_t memoryBudget = 0;
        double secondsPerByte = 0.0; // EMA throughput estimate, 0 if unmeasured
        int failures = 0;            // consecutive failures
        std::vector<Slot> contexts;
    };

  public:
    class Lease {
      public:
        Lease() = default;
        ~Lease();
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        Lease(Lease&& other) noexcept;
        Lease& operator=(Lease&&) = delete;

        explicit operator bool() const { return m_slot != nullptr; }
        ScopedCasContext& context() const { return m_slot->context; }
        size_t gpuIndex() const { return m_gpuIndex; }
        void setFailed() { m_failed = true; } // destroys context on release

      private:
        friend class GpuContextPool;
        Lease(GpuContextPool* pool, Slot* slot, size_t gpuIndex) : m_pool(pool), m_slot(slot), m_gpuIndex(gpuIndex) {}

        GpuContextPool* m_pool = nullptr;
        Slot* m_slot = nullptr;
        size_t m_gpuIndex = 0;
        bool m_failed = false;
    };

    GpuContextPool(const BackendManager& manager, const std::vector<GpuTarget>& targets);

    // wait for context with enough VRAM, exclusive drains GPU and frees idle contexts
    // returns empty lease on cancel or when no GPU is usable
    Lease acquire(size_t bytes, bool exclusive, const std::vector<size_t>& excludedGpus = {});
    void cancel();
    QString error() const;

  private:
    static size_t usableContexts(const Gpu& gpu);
    std::vector<Gpu*> candidates(const std::vector<size_t>& excludedGpus);
    static Gpu* findGpu(const std::vector<Gpu*>& gpus, size_t bytes, bool exclusive);
    static Slot& takeSlot(Gpu& gpu, size_t bytes, bool exclusive);
    Lease startLease(Slot& slot, size_t gpuIndex, size_t bytes);
    void release(Slot& slot, size_t gpuIndex, bool failed);

    const BackendManager& m_manager;
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    std::vector<Gpu> m_gpus;
    bool m_cancelled = false;
    QString m_error;
};
