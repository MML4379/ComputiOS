#include "smp.hpp"
#include "acpi.hpp"
#include "apic.hpp"
#include "cpu_local.hpp"
#include "idt.hpp"
#include "io.hpp"
#include <libk/kprint.hpp>
#include <libk/memory.hpp>
#include <mm/heap.hpp>
#include <mm/vmm.hpp>
#include <proc/scheduler.hpp>

extern "C" {
    extern const uint8_t ap_trampoline_start[];
    extern const uint8_t ap_trampoline_end[];
    void syscall_init();
}

namespace {
    constexpr uint64_t AP_TRAMPOLINE_PHYS = 0x8000ULL;
    constexpr uint8_t AP_TRAMPOLINE_VEC = 0x08;
    constexpr uint64_t AP_MAILBOX_PHYS = 0x8F00ULL;
    constexpr size_t AP_KSTACK_SIZE = 16384;

    struct ApMailbox {
        uint64_t cr3;
        uint64_t stack_top;
        uint64_t entry_fn;
        uint32_t cpu_id;
        uint32_t lapic_id;
        volatile uint32_t ready_flag;
    } __attribute__((packed));

    static_assert(__builtin_offsetof(ApMailbox, cr3) == 0, "ApMailbox cr3 offset");
    static_assert(__builtin_offsetof(ApMailbox, stack_top) == 8, "ApMailbox stack_top offset");
    static_assert(__builtin_offsetof(ApMailbox, entry_fn) == 16, "ApMailbox entry_fn offset");
    static_assert(__builtin_offsetof(ApMailbox, cpu_id) == 24, "ApMailbox cpu_id offset");
    static_assert(__builtin_offsetof(ApMailbox, lapic_id) == 28, "ApMailbox lapic_id offset");
    static_assert(__builtin_offsetof(ApMailbox, ready_flag) == 32, "ApMailbox ready_flag offset");

    uint32_t g_online_cpus = 1;

    void enable_sse_local() {
        uint64_t cr0, cr4;
        asm volatile("mov %%cr0, %0" : "=r"(cr0));
        cr0 &= ~(1ULL << 2);
        cr0 |= (1ULL << 1);
        asm volatile("mov %0, %%cr0" :: "r"(cr0) : "memory");

        asm volatile("mov %%cr4, %0" : "=r"(cr4));
        cr4 |= (1ULL << 9) | (1ULL << 10);
        asm volatile("mov %0, %%cr4" :: "r"(cr4) : "memory");

        asm volatile("fninit");
    }

    void pit_delay_us(uint32_t us) {
        while (us > 0) {
            uint32_t chunk = (us > 10000) ? 10000 : us;
            uint32_t count = (chunk * 1193u + 500u) / 1000u;
            if (count < 2) count = 2;
            if (count > 0xFFFFu) count = 0xFFFFu;

            uint8_t port61 = inb(0x61);
            outb(0x61, (uint8_t)(port61 & 0xFC));
            outb(0x61, (uint8_t)((port61 & 0xFC) | 0x01));
            outb(0x43, 0xB0);
            outb(0x42, (uint8_t)(count & 0xFF));
            outb(0x42, (uint8_t)(count >> 8));

            while ((inb(0x61) & 0x20) == 0) {
                asm volatile("pause");
            }
            us -= chunk;
        }
    }

    extern "C" void ap_main_entry(uint32_t cpu_id, uint32_t lapic_id) {
        auto* mb = reinterpret_cast<ApMailbox*>(AP_MAILBOX_PHYS);
        uint64_t kstack_top = mb->stack_top;

        enable_sse_local();
        cpu_init_ap(cpu_id, lapic_id, kstack_top);
        idt_load();
        syscall_init();
        apic::init_ap();
        scheduler::init_ap();
        vmm::init_ap_tlb();

        __atomic_add_fetch(&g_online_cpus, 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&mb->ready_flag, 1u, __ATOMIC_RELEASE);

        kprintf("SMP: CPU %u (LAPIC %u) online\n", cpu_id, lapic_id);

        asm volatile("sti");
        for (;;) {
            asm volatile("hlt");
        }
    }
}

namespace smp {
    void init() {
        g_online_cpus = 1;
        if (!apic::enabled()) {
            kputs("SMP: APIC not enabled, staying single-core");
            return;
        }

        const auto& m = acpi::madt();
        if (!m.found || m.cpu_count <= 1) {
            kputs("SMP: single CPU detected");
            return;
        }

        size_t tramp_size = (size_t)(ap_trampoline_end - ap_trampoline_start);
        if (tramp_size == 0 || tramp_size > (AP_MAILBOX_PHYS - AP_TRAMPOLINE_PHYS)) {
            kputs("SMP: trampoline size invalid");
            return;
        }

        uint64_t kcr3 = vmm::kernel_cr3();
        if (kcr3 == 0 || kcr3 >= 0x100000000ULL) {
            kprintf("SMP: kernel CR3 out of 32-bit range (%x)\n", kcr3);
            return;
        }

        memcpy(reinterpret_cast<void*>(AP_TRAMPOLINE_PHYS), ap_trampoline_start, tramp_size);

        uint32_t bsp_lapic = apic::lapic_id();
        auto* mb = reinterpret_cast<ApMailbox*>(AP_MAILBOX_PHYS);

        for (uint32_t i = 0; i < m.cpu_count; i++) {
            uint32_t target_lapic = m.lapic_ids[i];
            if (target_lapic == bsp_lapic) continue;

            int slot = cpu_register_slot(target_lapic);
            if (slot <= 0) continue;

            uint8_t* kstack = (uint8_t*)kmalloc(AP_KSTACK_SIZE);
            if (!kstack) {
                kprintf("SMP: failed to allocate stack for CPU %d\n", slot);
                continue;
            }
            uint64_t ktop = ((uint64_t)(kstack + AP_KSTACK_SIZE)) & ~0xFull;

            mb->cr3 = kcr3;
            mb->stack_top = ktop;
            mb->entry_fn = reinterpret_cast<uint64_t>(&ap_main_entry);
            mb->cpu_id = (uint32_t)slot;
            mb->lapic_id = target_lapic;
            __atomic_store_n(&mb->ready_flag, 0u, __ATOMIC_RELEASE);

            apic::send_init_ipi(target_lapic);
            pit_delay_us(10000);

            bool booted = false;
            for (int attempt = 0; attempt < 2 && !booted; attempt++) {
                apic::send_sipi(target_lapic, AP_TRAMPOLINE_VEC);
                for (int wait_ms = 0; wait_ms < 50; wait_ms++) {
                    if (__atomic_load_n(&mb->ready_flag, __ATOMIC_ACQUIRE) != 0) {
                        booted = true;
                        break;
                    }
                    pit_delay_us(1000);
                }
            }

            if (!booted) {
                kprintf("SMP: CPU %d (LAPIC %u) timed out\n", slot, target_lapic);
                kfree(kstack);
            }
        }

        kprintf("SMP: %u/%u CPUs online\n", online_cpus(), m.cpu_count);
    }

    uint32_t online_cpus() {
        return __atomic_load_n(&g_online_cpus, __ATOMIC_ACQUIRE);
    }
}