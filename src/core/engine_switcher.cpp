#include "core/engine_switcher.h"

namespace zero {

EngineSwitcher::~EngineSwitcher() {
    // The audio thread is stopped by now (the daemon joins it first).
    delete staged_.exchange(nullptr);
    delete applied_.exchange(nullptr);
}

void EngineSwitcher::request(const std::string& engineId) {
    std::lock_guard<std::mutex> lock(requestMutex_);
    requestedId_ = engineId;
    requested_ = true;
}

EngineSwitcher::Prepared EngineSwitcher::prepare(std::string* failedId) {
    std::string id;
    {
        std::lock_guard<std::mutex> lock(requestMutex_);
        if (!requested_) return Prepared::Nothing;
        requested_ = false;
        id = requestedId_;
    }
    auto e = registry_.create(id);
    if (!e || !e->initialize(sampleRate_, maxBlockSize_)) {
        ++failures_;
        if (failedId) *failedId = id;
        return Prepared::Failed;
    }
    // exchange, not store: if the audio thread has not taken the previous
    // staged engine, it is ours again and can be freed here.
    delete staged_.exchange(e.release(), std::memory_order_acq_rel);
    return Prepared::Staged;
}

SynthEngine* EngineSwitcher::take() {
    if (applied_.load(std::memory_order_acquire) != nullptr) return nullptr;
    SynthEngine* e = staged_.exchange(nullptr, std::memory_order_acq_rel);
    if (e) applied_.store(e, std::memory_order_release);
    return e;
}

std::unique_ptr<SynthEngine> EngineSwitcher::collect() {
    return std::unique_ptr<SynthEngine>(applied_.exchange(nullptr, std::memory_order_acq_rel));
}

} // namespace zero
