#pragma once
#include <stdint.h>
#include <stddef.h>
#include <common/kdrv.hpp>

extern const kapi::KernelApi* g_kapi;

extern "C" void* memcpy(void* dst, const void* src, size_t n);
extern "C" void* memset(void* dst, int v, size_t n);

namespace drv {
    struct Spinlock {
        volatile uint8_t flag = 0;

        bool try_lock() {
            return !__atomic_test_and_set(&flag, __ATOMIC_ACQUIRE);
        }

        void lock() {
            while (__atomic_test_and_set(&flag, __ATOMIC_ACQUIRE)) {
                while (__atomic_load_n(&flag, __ATOMIC_RELAXED)) {
                    asm volatile("pause");
                }
            }
        }

        void unlock() {
            __atomic_clear(&flag, __ATOMIC_RELEASE);
        }
    };

    class ScopedIrqLock {
        Spinlock& lk;
        uint64_t rflags;
    public:
        explicit ScopedIrqLock(Spinlock& l) : lk(l), rflags(0) {
            asm volatile("pushfq; pop %0; cli" : "=r"(rflags) :: "memory");
            lk.lock();
        }
        ~ScopedIrqLock() {
            lk.unlock();
            if (rflags & (1ULL << 9)) asm volatile("sti" ::: "memory");
        }
    };

    inline uint8_t inb(uint16_t port) {
        uint8_t v;
        asm volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
        return v;
    }

    inline void outb(uint16_t port, uint8_t v) {
        asm volatile("outb %0, %1" :: "a"(v), "Nd"(port));
    }
}