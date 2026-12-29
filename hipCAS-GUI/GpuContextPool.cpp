#include "GpuContextPool.h"
#include <algorithm>
#include <cstdint>
#include <utility>

namespace {
constexpr size_t kContextsPerGpu = 4;
constexpr size_t kContextsPerSmallGpu = 2;
constexpr int kSmallGpuComputeUnits = 4;
// deprioritize GPU after this many consecutive failures
constexpr int kMaxFailures = 3;
} // namespace

GpuContextPool::Lease::Lease(Lease&& other) noexcept : m_pool(other.m_pool), m_slot(std::exchange(other.m_slot, nullptr)), m_gpuIndex(other.m_gpuIndex), m_failed(other.m_failed) {}

GpuContextPool::Lease::~Lease() {
    if (m_slot)
        m_pool->release(*m_slot, m_gpuIndex, m_failed);
}

GpuContextPool::GpuContextPool(const BackendManager& manager, const std::vector<GpuTarget>& targets) : m_manager(manager) {
    for (const GpuTarget& target : targets) {
        Gpu gpu;
        gpu.target = target;
        // stay under 80% of free VRAM to avoid WDDM spilling to system RAM
        const size_t freeBytes = manager.freeMemory(target);
        gpu.memoryBudget = freeBytes > 0 ? freeBytes / 10 * 8 : SIZE_MAX;
        const bool isSmall = target.computeUnits > 0 && target.computeUnits <= kSmallGpuComputeUnits;
        gpu.contexts.resize(isSmall ? kContextsPerSmallGpu : kContextsPerGpu);
        m_gpus.push_back(std::move(gpu));
    }
}

GpuContextPool::Lease GpuContextPool::acquire(const size_t bytes, const bool exclusive, const std::vector<size_t>& excludedGpus) {
    std::unique_lock lock(m_mutex);
    while (!m_cancelled) {
        const std::vector<Gpu*> gpus = candidates(excludedGpus);
        if (gpus.empty())
            break;
        Gpu* gpu = findGpu(gpus, bytes, exclusive);
        if (!gpu) {
            m_changed.wait(lock);
            continue;
        }

        Slot& slot = takeSlot(*gpu, bytes, exclusive);
        const size_t gpuIndex = static_cast<size_t>(gpu - m_gpus.data());
        if (slot.created)
            return startLease(slot, gpuIndex, bytes);

        lock.unlock();
        QString error;
        const bool created = slot.context.initializeFor(m_manager, gpu->target, &error);
        lock.lock();
        slot.created = created;
        if (created)
            return startLease(slot, gpuIndex, bytes);

        slot.usable = false;
        slot.busy = false;
        slot.bytes = 0;
        m_error = gpu->target.displayLabel + ": " + error;
        m_changed.notify_all();
    }
    return {};
}

void GpuContextPool::cancel() {
    {
        const std::lock_guard lock(m_mutex);
        m_cancelled = true;
    }
    m_changed.notify_all();
}

QString GpuContextPool::error() const {
    const std::lock_guard lock(m_mutex);
    return m_error;
}

size_t GpuContextPool::usableContexts(const Gpu& gpu) {
    return static_cast<size_t>(std::count_if(gpu.contexts.begin(), gpu.contexts.end(), [](const Slot& slot) { return slot.usable; }));
}

std::vector<GpuContextPool::Gpu*> GpuContextPool::candidates(const std::vector<size_t>& excludedGpus) {
    std::vector<Gpu*> gpus;
    for (size_t i = 0; i < m_gpus.size(); ++i) {
        if (usableContexts(m_gpus[i]) > 0 && std::find(excludedGpus.begin(), excludedGpus.end(), i) == excludedGpus.end())
            gpus.push_back(&m_gpus[i]);
    }
    const auto isFailing = [](const Gpu* gpu) { return gpu->failures >= kMaxFailures; };
    if (!std::all_of(gpus.begin(), gpus.end(), isFailing))
        std::erase_if(gpus, isFailing);
    return gpus;
}

// pick GPU with lowest estimated finish time, nullptr if all busy or over budget
GpuContextPool::Gpu* GpuContextPool::findGpu(const std::vector<Gpu*>& gpus, const size_t bytes, const bool exclusive) {
    Gpu* best = nullptr;
    std::pair<double, size_t> bestCost;
    for (Gpu* gpu : gpus) {
        size_t busy = 0;
        size_t busyBytes = 0;
        for (const Slot& slot : gpu->contexts) {
            busy += slot.busy ? 1 : 0;
            busyBytes += slot.busy ? slot.bytes : 0;
        }
        // always allow at least one image even if larger than budget
        const bool fits = busy == 0 || (!exclusive && busyBytes <= gpu->memoryBudget && bytes <= gpu->memoryBudget - busyBytes);
        const std::pair cost(gpu->secondsPerByte * static_cast<double>(busy + 1), busy);
        if (busy < usableContexts(*gpu) && fits && (!best || cost < bestCost)) {
            best = gpu;
            bestCost = cost;
        }
    }
    return best;
}

GpuContextPool::Slot& GpuContextPool::takeSlot(Gpu& gpu, const size_t bytes, const bool exclusive) {
    // pick largest idle context to reuse buffers
    Slot* taken = nullptr;
    for (Slot& slot : gpu.contexts) {
        if (slot.usable && !slot.busy && (!taken || slot.bytes > taken->bytes))
            taken = &slot;
    }
    taken->busy = true;
    taken->bytes = std::max(taken->bytes, bytes);

    size_t usedBytes = 0;
    for (const Slot& slot : gpu.contexts)
        usedBytes += slot.bytes;
    for (Slot& slot : gpu.contexts) {
        if (!slot.busy && slot.bytes > 0 && (exclusive || usedBytes > gpu.memoryBudget)) {
            slot.context.reset();
            slot.created = false;
            slot.warm = false;
            usedBytes -= std::exchange(slot.bytes, 0);
        }
    }
    return *taken;
}

GpuContextPool::Lease GpuContextPool::startLease(Slot& slot, const size_t gpuIndex, const size_t bytes) {
    const auto& contexts = m_gpus[gpuIndex].contexts;
    slot.busyAtStart = static_cast<size_t>(std::count_if(contexts.begin(), contexts.end(), [](const Slot& s) { return s.busy; }));
    slot.startBytes = bytes;
    slot.startTime = std::chrono::steady_clock::now();
    return Lease(this, &slot, gpuIndex);
}

void GpuContextPool::release(Slot& slot, const size_t gpuIndex, const bool failed) {
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - slot.startTime).count();
    if (failed)
        slot.context.reset();
    {
        const std::lock_guard lock(m_mutex);
        Gpu& gpu = m_gpus[gpuIndex];
        gpu.failures = failed ? gpu.failures + 1 : 0;
        if (failed) {
            slot.created = false;
            slot.warm = false;
            slot.bytes = 0;
        } else if (std::exchange(slot.warm, true) && slot.startBytes > 0) {
            double& average = gpu.secondsPerByte;
            const double measured = seconds / static_cast<double>(slot.startBytes) / static_cast<double>(slot.busyAtStart);
            average = average > 0.0 ? 0.8 * average + 0.2 * measured : measured;
        }
        slot.busy = false;
    }
    m_changed.notify_all();
}
