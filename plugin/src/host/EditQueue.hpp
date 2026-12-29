#pragma once
// The window's edits on their way to the audio thread, in order: a lock-free ring, one thread at each end.
// What finds no room waits on the window's side (a host that is not processing takes nothing).
#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <vector>

namespace pe::host {

struct Edit {
    enum Kind : uint8_t { Begin, End, Set, Note }; // a gesture's ends, a parameter's value, a key
    Kind kind;
    uint32_t index = 0; // the parameter's (not Note)
    float value = 0;    // Set
    uint8_t midi[3] = {}; // Note
};

class EditQueue {
public:
    static constexpr uint32_t kRoom = 1024; // a power of two

    explicit EditQueue(uint32_t params)
        : fLast(params)
    {
    }

    // ---- the window's thread
    void push(const Edit& e)
    {
        if (e.kind == Edit::Set && e.index < fLast.size())
            fLast[e.index] = { fPushed + 1, e.value };
        ++fPushed;
        fWaiting.push_back(e);
        retry();
    }
    /// what waited for room, as far as there is some now
    void retry()
    {
        uint64_t to = fWritten.load(std::memory_order_relaxed);
        for (; !fWaiting.empty() && to - fTaken.load(std::memory_order_acquire) < kRoom; fWaiting.pop_front())
            fRing[to++ % kRoom] = fWaiting.front();
        fWritten.store(to, std::memory_order_release);
    }
    bool pending() const { return fTaken.load(std::memory_order_acquire) != fPushed; }
    /// the parameter's value, if it was set here and is not taken yet
    bool pendingValue(uint32_t index, float& out) const
    {
        if (index >= fLast.size() || fLast[index].number <= fTaken.load(std::memory_order_acquire))
            return false;
        out = fLast[index].value;
        return true;
    }

    // ---- the thread that has the audio side (process(), or a flush while there is no processing)
    template <typename F> void drain(F&& take)
    {
        const uint64_t to = fWritten.load(std::memory_order_acquire);
        for (uint64_t at = fTaken.load(std::memory_order_relaxed); at != to;) {
            take(fRing[at % kRoom]);
            fTaken.store(++at, std::memory_order_release);
        }
    }

private:
    struct Last {
        uint64_t number = 0; // the edit's, from 1
        float value = 0;
    };
    std::array<Edit, kRoom> fRing {};
    std::atomic<uint64_t> fWritten { 0 }, fTaken { 0 };
    // the window's thread
    uint64_t fPushed = 0;
    std::deque<Edit> fWaiting;
    std::vector<Last> fLast;
};

} // namespace pe::host
