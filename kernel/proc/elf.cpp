#include "elf.hpp"
#include "scheduler.hpp"

#include <kernel/fs/vfs.hpp>
#include <kernel/mm/vmm.hpp>
#include <kernel/mm/memory_manager.hpp>
#include <kernel/mm/heap.hpp>
#include <kernel/libk/memory.hpp>
#include <kernel/libk/kprint.hpp>
#include <kernel/obmgr/process.hpp>

namespace elf {
    static constexpr uint16_t ET_EXEC = 2;
    static constexpr uint16_t ET_DYN = 3;
    static constexpr uint16_t EM_X86_64 = 62;
    static constexpr uint32_t PT_LOAD = 1;

    static constexpr uint64_t USER_STACK_BASE = 0x0000008010000000ULL;
    static constexpr size_t USER_STACK_PAGES = 16; // 64 KiB user stack

    struct Elf64Ehdr {
        uint8_t  e_ident[16];
        uint16_t e_type;
        uint16_t e_machine;
        uint32_t e_version;
        uint64_t e_entry;
        uint64_t e_phoff;
        uint64_t e_shoff;
        uint32_t e_flags;
        uint16_t e_ehsize;
        uint16_t e_phentsize;
        uint16_t e_phnum;
        uint16_t e_shentsize;
        uint16_t e_shnum;
        uint16_t e_shstrndx;
    } __attribute__((packed));

    struct Elf64Phdr {
        uint32_t p_type;
        uint32_t p_flags;
        uint64_t p_offset;
        uint64_t p_vaddr;
        uint64_t p_paddr;
        uint64_t p_filesz;
        uint64_t p_memsz;
        uint64_t p_align;
    } __attribute__((packed));

    struct MappedPage {
        uint64_t vpage;
        uint64_t pframe;
    };

    static uint64_t get_or_map_page(uint64_t cr3, uint64_t vpage, MappedPage* pages, int& count, int max_pages) {
        for (int i = 0; i < count; i++) {
            if (pages[i].vpage == vpage) {
                return pages[i].pframe;
            }
        }
        if (count >= max_pages) return 0;

        uint64_t phys = pmm::alloc_frame();
        if (!phys) return 0;

        memset((void*)phys, 0, 4096);
        uint64_t flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
        if (!vmm::map_page_in(cr3, vpage, phys, flags)) return 0;

        pages[count++] = { vpage, phys };
        return phys;
    }

    int spawn_from_memory(const void* data, size_t size, const char* name) {
        if (!data || size < sizeof(Elf64Ehdr)) return -1;

        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(data);
        const auto* ehdr   = reinterpret_cast<const Elf64Ehdr*>(bytes);

        if (ehdr->e_ident[0] != 0x7F || ehdr->e_ident[1] != 'E' ||
            ehdr->e_ident[2] != 'L'  || ehdr->e_ident[3] != 'F') {
            kputs("ELF: invalid magic");
            return -1;
        }
        if (ehdr->e_ident[4] != 2 || ehdr->e_ident[5] != 1) {
            kputs("ELF: not 64-bit little-endian");
            return -1;
        }
        if ((ehdr->e_type != ET_EXEC && ehdr->e_type != ET_DYN) || ehdr->e_machine != EM_X86_64) {
            kputs("ELF: unsupported type or architecture");
            return -1;
        }
        if (ehdr->e_phoff + (uint64_t)ehdr->e_phnum * ehdr->e_phentsize > size) {
            kputs("ELF: program headers out of bounds");
            return -1;
        }

        uint64_t cr3 = vmm::create_address_space();
        if (!cr3) return -1;

        constexpr int MAX_ELF_PAGES = 4096; // up to 16 MiB per image
        auto* mapped = (MappedPage*)kmalloc(sizeof(MappedPage) * MAX_ELF_PAGES);
        if (!mapped) return -1;
        int mapped_count = 0;

        for (uint16_t i = 0; i < ehdr->e_phnum; i++) {
            const auto* ph = reinterpret_cast<const Elf64Phdr*>(
                bytes + ehdr->e_phoff + (uint64_t)i * ehdr->e_phentsize
            );
            if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;
            if (ph->p_offset + ph->p_filesz > size) {
                kputs("ELF: segment out of bounds");
                kfree(mapped);
                return -1;
            }

            uint64_t seg_start  = ph->p_vaddr;
            uint64_t seg_end    = ph->p_vaddr + ph->p_memsz;
            uint64_t file_end   = ph->p_vaddr + ph->p_filesz;
            uint64_t page_start = seg_start & ~0xFFFULL;
            uint64_t page_end   = (seg_end + 0xFFFULL) & ~0xFFFULL;

            for (uint64_t vpage = page_start; vpage < page_end; vpage += 4096) {
                uint64_t phys = get_or_map_page(cr3, vpage, mapped, mapped_count, MAX_ELF_PAGES);
                if (!phys) {
                    kprintf("ELF: failed mapping page 0x%llx (count=%d)\n", vpage, mapped_count);
                    kfree(mapped);
                    return -1;
                }

                // Copy any initialized file bytes that fall inside this page
                uint64_t copy_lo = (vpage > seg_start) ? vpage : seg_start;
                uint64_t copy_hi = ((vpage + 4096) < file_end) ? (vpage + 4096) : file_end;
                if (copy_lo < copy_hi) {
                    uint64_t dst_off = copy_lo - vpage;
                    uint64_t src_off = ph->p_offset + (copy_lo - seg_start);
                    memcpy((void*)(phys + dst_off), bytes + src_off, copy_hi - copy_lo);
                }
            }
        }
        kfree(mapped);

        // Map user stack
        uint64_t uflags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
        for (size_t i = 0; i < USER_STACK_PAGES; i++) {
            uint64_t phys = pmm::alloc_frame();
            if (!phys) return -1;
            memset((void*)phys, 0, 4096);
            if (!vmm::map_page_in(cr3, USER_STACK_BASE + i * 4096, phys, uflags)) return -1;
        }

        uint64_t user_rsp = USER_STACK_BASE + (USER_STACK_PAGES * 4096);
        return scheduler::spawn_address_space(cr3, ehdr->e_entry, user_rsp, name);
    }

    int spawn(const char* vfs_path) {
        vfs::FileInfo info{};
        if (!vfs::stat(vfs_path, &info) || info.size == 0) {
            kprintf("ELF: file not found '%s'\n", vfs_path);
            return -1;
        }

        uint8_t* buf = (uint8_t*)kmalloc(info.size);
        if (!buf) return -1;

        size_t got = 0;
        bool ok = vfs::read_file(vfs_path, buf, info.size, &got);
        int pid = (ok && got == info.size) ? spawn_from_memory(buf, got, vfs_path) : -1;

        kfree(buf);
        if (pid >= 0) {
            constexpr const char* DRV_PREFIX = "1:/cpos/system/drivers/";
            bool is_driver = true;
            for (int i = 0; DRV_PREFIX[i]; i++) {
                if (vfs_path[i] != DRV_PREFIX[i]) { is_driver = false; break; }
            }
            if (is_driver) {
                scheduler::set_caps(pid, scheduler::CAP_DRIVER);
                kprintf("ELF: spawned UDM driver '%s' as PID %d\n", vfs_path, pid);
            } else {
                kprintf("ELF: spawned '%s' as PID %d\n", vfs_path, pid);
            }
        }
        return pid;
    }
}