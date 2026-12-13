#include "elf.hpp"
#include "scheduler.hpp"

#include <kernel/fs/vfs.hpp>
#include <kernel/mm/vmm.hpp>
#include <kernel/mm/memory_manager.hpp>
#include <kernel/mm/heap.hpp>
#include <kernel/libk/memory.hpp>
#include <kernel/libk/kprint.hpp>

namespace elf {
    static constexpr uint16 ET_EXEC = 2;
    static constexpr uint16 ET_DYN = 3;
    static constexpr uint16 EM_X86_64 = 62;
    static constexpr uint32 PT_LOAD = 1;

    static constexpr uint64 USER_STACK_BASE = 0x0000008000100000ULL;
    static constexpr size_t USER_STACK_PAGES = 4; // 16 KiB user stack

    struct Elf64Ehdr {
        uint8  e_ident[16];
        uint16 e_type;
        uint16 e_machine;
        uint32 e_version;
        uint64 e_entry;
        uint64 e_phoff;
        uint64 e_shoff;
        uint32 e_flags;
        uint16 e_ehsize;
        uint16 e_phentsize;
        uint16 e_phnum;
        uint16 e_shentsize;
        uint16 e_shnum;
        uint16 e_shstrndx;
    } __attribute__((packed));

    struct Elf64Phdr {
        uint32 p_type;
        uint32 p_flags;
        uint64 p_offset;
        uint64 p_vaddr;
        uint64 p_paddr;
        uint64 p_filesz;
        uint64 p_memsz;
        uint64 p_align;
    } __attribute__((packed));

    struct MappedPage {
        uint64 vpage;
        uint64 pframe;
    };

    static uint64 get_or_map_page(uint64 cr3, uint64 vpage, MappedPage* pages, int& count, int max_pages) {
        for (int i = 0; i < count; i++) {
            if (pages[i].vpage == vpage) {
                return pages[i].pframe;
            }
        }
        if (count >= max_pages) return 0;

        uint64 phys = pmm::alloc_frame();
        if (!phys) return 0;

        memset((void*)phys, 0, 4096);
        uint64 flags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
        if (!vmm::map_page_in(cr3, vpage, phys, flags)) return 0;

        pages[count++] = { vpage, phys };
        return phys;
    }

    int spawn_from_memory(const void* data, size_t size) {
        if (!data || size < sizeof(Elf64Ehdr)) return -1;

        const uint8* bytes = reinterpret_cast<const uint8*>(data);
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
        if (ehdr->e_phoff + (uint64)ehdr->e_phnum * ehdr->e_phentsize > size) {
            kputs("ELF: program headers out of bounds");
            return -1;
        }

        uint64 cr3 = vmm::create_address_space();
        if (!cr3) return -1;

        constexpr int MAX_ELF_PAGES = 128; // up to 512 KiB per image
        MappedPage mapped[MAX_ELF_PAGES];
        int mapped_count = 0;

        for (uint16 i = 0; i < ehdr->e_phnum; i++) {
            const auto* ph = reinterpret_cast<const Elf64Phdr*>(
                bytes + ehdr->e_phoff + (uint64)i * ehdr->e_phentsize
            );
            if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;
            if (ph->p_offset + ph->p_filesz > size) {
                kputs("ELF: segment out of bounds");
                return -1;
            }

            uint64 seg_start  = ph->p_vaddr;
            uint64 seg_end    = ph->p_vaddr + ph->p_memsz;
            uint64 file_end   = ph->p_vaddr + ph->p_filesz;
            uint64 page_start = seg_start & ~0xFFFULL;
            uint64 page_end   = (seg_end + 0xFFFULL) & ~0xFFFULL;

            for (uint64 vpage = page_start; vpage < page_end; vpage += 4096) {
                uint64 phys = get_or_map_page(cr3, vpage, mapped, mapped_count, MAX_ELF_PAGES);
                if (!phys) return -1;

                // Copy any initialized file bytes that fall inside this page
                uint64 copy_lo = (vpage > seg_start) ? vpage : seg_start;
                uint64 copy_hi = ((vpage + 4096) < file_end) ? (vpage + 4096) : file_end;
                if (copy_lo < copy_hi) {
                    uint64 dst_off = copy_lo - vpage;
                    uint64 src_off = ph->p_offset + (copy_lo - seg_start);
                    memcpy((void*)(phys + dst_off), bytes + src_off, copy_hi - copy_lo);
                }
            }
        }

        // Map user stack
        uint64 uflags = vmm::PAGE_PRESENT | vmm::PAGE_RW | vmm::PAGE_USER;
        for (size_t i = 0; i < USER_STACK_PAGES; i++) {
            uint64 phys = pmm::alloc_frame();
            if (!phys) return -1;
            memset((void*)phys, 0, 4096);
            if (!vmm::map_page_in(cr3, USER_STACK_BASE + i * 4096, phys, uflags)) return -1;
        }

        uint64 user_rsp = USER_STACK_BASE + (USER_STACK_PAGES * 4096);
        return scheduler::spawn_address_space(cr3, ehdr->e_entry, user_rsp);
    }

    int spawn(const char* vfs_path) {
        vfs::FileInfo info{};
        if (!vfs::stat(vfs_path, &info) || info.size == 0) {
            kprintf("ELF: file not found '%s'\n", vfs_path);
            return -1;
        }

        uint8* buf = (uint8*)kmalloc(info.size);
        if (!buf) return -1;

        size_t got = 0;
        bool ok = vfs::read_file(vfs_path, buf, info.size, &got);
        int pid = (ok && got == info.size) ? spawn_from_memory(buf, got) : -1;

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