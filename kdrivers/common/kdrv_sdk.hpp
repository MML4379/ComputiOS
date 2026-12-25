#pragma once
#include <stdint.h>
#include <stddef.h>
#include <common/kdrv.hpp>

extern const kapi::KernelApi* g_kapi;

#define KDRV_EXPORT __attribute__((visibility("default")))

extern "C" {
    void* memcpy(void* dst, const void* src, size_t n);
    void* memmove(void* dst, const void* src, size_t n);
    void* memset(void* dst, int v, size_t n);
    int memcmp(const void* a, const void* b, size_t n);
}

namespace kdrv_sdk {
    inline void outb(uint16_t port, uint8_t val) {
        asm volatile("outb %0, %1" :: "a"(val), "Nd"(port));
    }

    inline uint8_t inb(uint16_t port) {
        uint8_t ret;
        asm volatile("inb %1, %0" : "=a"(ret) : "Nd"(port));
        return ret;
    }

    struct Spinlock {
        volatile uint8_t locked = 0;

        bool try_lock() {
            return __atomic_test_and_set(&locked, __ATOMIC_ACQUIRE) == false;
        }

        void lock() {
            while (__atomic_test_and_set(&locked, __ATOMIC_ACQUIRE)) {
                asm volatile("pause");
            }
        }

        void unlock() {
            __atomic_clear(&locked, __ATOMIC_RELEASE);
        }
    };

    struct ScopedIrqLock {
        Spinlock& lk;
        uint64_t rflags;

        explicit ScopedIrqLock(Spinlock& l) : lk(l), rflags(0) {
            asm volatile("pushfq; pop %0; cli" : "=r"(rflags) :: "memory");
            lk.lock();
        }

        ~ScopedIrqLock() {
            lk.unlock();
            if (rflags & (1ULL << 9)) {
                asm volatile("sti" ::: "memory");
            }
        }
    };
}