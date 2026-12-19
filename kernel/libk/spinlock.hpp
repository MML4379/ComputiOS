#pragma once
#include <stdint.h>

class Spinlock {
public:
    constexpr Spinlock() : m_locked(0) {}

    void lock() {
        while (__atomic_exchange_n(&m_locked, 1, __ATOMIC_ACQUIRE) != 0) {
            while (__atomic_load_n(&m_locked, __ATOMIC_RELAXED) != 0) {
                asm volatile("pause");
            }
        }
    }

    bool try_lock() {
        return __atomic_exchange_n(&m_locked, 1, __ATOMIC_ACQUIRE) == 0;
    }

    void unlock() {
        __atomic_store_n(&m_locked, 0, __ATOMIC_RELEASE);
    }

    uint64_t lock_irqsave() {
        uint64_t rflags;
        asm volatile("pushfq; pop %0; cli" : "=r"(rflags) :: "memory");
        lock();
        return rflags;
    }

    void unlock_irqrestore(uint64_t rflags) {
        unlock();
        if (rflags & (1ULL << 9)) {
            asm volatile("sti" ::: "memory");
        }
    }

private:
    volatile uint32_t m_locked;
};

class ScopedIrqLock {
public:
    explicit ScopedIrqLock(Spinlock& lock) : m_lock(lock), m_rflags(lock.lock_irqsave()) {}
    ~ScopedIrqLock() { m_lock.unlock_irqrestore(m_rflags); }

    ScopedIrqLock(const ScopedIrqLock&) = delete;
    ScopedIrqLock& operator=(const ScopedIrqLock&) = delete;

private:
    Spinlock& m_lock;
    uint64_t m_rflags;
};