#pragma once
// The states on their way to the window through the audio thread, which alone may write the event port: one slot per
// state, holding the message to send. Other threads put a message in, a newer one in an older one's place; the audio
// thread takes it out, and never blocks, allocates or frees (what it has sent is freed by the next to put one in).
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace pe::host {

class StateOutbox {
public:
    explicit StateOutbox(uint32_t states)
        : fSlots(states)
    {
    }
    ~StateOutbox()
    {
        for (auto& s : fSlots)
            delete s.load();
        freeSent();
    }
    StateOutbox(const StateOutbox&) = delete;
    StateOutbox& operator=(const StateOutbox&) = delete;

    // ---- any thread but the audio thread
    /// `make` gives the state's message; one at a time, so that what was read last is what is sent last
    template <typename F> void post(uint32_t state, F&& make)
    {
        const std::lock_guard<std::mutex> lock(fMutex);
        freeSent();
        delete fSlots[state].exchange(new Message { make() }, std::memory_order_acq_rel);
    }

    // ---- the audio thread
    /// each message to `send`; false: no room now, it stays for the next time
    template <typename F> void drain(F&& send)
    {
        for (auto& slot : fSlots) {
            if (slot.load(std::memory_order_relaxed) == nullptr)
                continue;
            Message* const m = slot.exchange(nullptr, std::memory_order_acquire);
            if (m == nullptr)
                continue;
            Message* none = nullptr;
            if (!send(m->bytes) && slot.compare_exchange_strong(none, m, std::memory_order_release, std::memory_order_relaxed))
                continue; // else a newer one came meanwhile
            m->next = fSent.load(std::memory_order_relaxed);
            while (!fSent.compare_exchange_weak(m->next, m, std::memory_order_release, std::memory_order_relaxed)) { }
        }
    }

private:
    struct Message {
        std::vector<uint8_t> bytes;
        Message* next = nullptr;
    };
    void freeSent()
    {
        for (Message* m = fSent.exchange(nullptr, std::memory_order_acquire); m != nullptr;) {
            Message* const next = m->next;
            delete m;
            m = next;
        }
    }

    std::mutex fMutex; // the putting side's
    std::vector<std::atomic<Message*>> fSlots;
    std::atomic<Message*> fSent { nullptr };
};

} // namespace pe::host
