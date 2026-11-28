/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "elf_stage.h"
#include <cstring>
#include <new>

namespace moco { namespace uwp {
namespace {
struct Header {
    unsigned char ident[16];
    std::uint16_t type, machine;
    std::uint32_t version;
    std::uint64_t entry, phoff, shoff;
    std::uint32_t flags;
    std::uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};
struct Program {
    std::uint32_t type, flags;
    std::uint64_t offset, vaddr, paddr, filesz, memsz, align;
};
static_assert(sizeof(Header) == 64 && sizeof(Program) == 56, "ELF64 layout");
}
std::int64_t StageElf(const void* bytes, std::size_t size, StagedElf& output)
{
    if (!bytes || size < sizeof(Header)) return -8;
    const auto input = static_cast<const unsigned char*>(bytes);
    Header header;
    std::memcpy(&header, input, sizeof(header));
    const unsigned char signature[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
    if (std::memcmp(header.ident, signature, sizeof(signature)) || header.machine != 62 ||
        header.version != 1 || header.ehsize != sizeof(Header) || header.phentsize != sizeof(Program) ||
        !header.phnum || header.phnum > 128 || header.phoff > size ||
        header.phnum > (size - header.phoff) / sizeof(Program)) return -8;
    if (header.type != 2) return -95;
    try {
        StagedElf next;
        next.memory.reset(new UserMmu());
        bool hasEntry = false;
        bool hasTls = false;
        for (unsigned i = 0; i < header.phnum; ++i) {
            Program ph;
            std::memcpy(&ph, input + header.phoff + i * sizeof(Program), sizeof(ph));
            if (ph.type == 2 || ph.type == 3) return -95; // dynamic or interpreter
            if (ph.type == 7) {
                if (hasTls || ph.filesz > ph.memsz || ph.offset > size || ph.filesz > size - ph.offset ||
                    ph.memsz > 1024 * 1024 || ph.align > 65536 ||
                    (ph.align > 1 && ((ph.align & (ph.align - 1)) || ph.vaddr % ph.align != ph.offset % ph.align)) ||
                    ph.vaddr < UserMmu::UserBegin || ph.vaddr >= UserMmu::UserEnd || ph.memsz > UserMmu::UserEnd - ph.vaddr)
                    return -8;
                hasTls = true;
                // PT_TLS is a userspace runtime template, not another mapping.
                continue;
            }
            if (ph.type == 0x6474e551 && (ph.flags & 1)) return -95; // executable GNU stack
            if (ph.type != 1) continue;
            if (ph.align > 1 && ((ph.align & (ph.align - 1)) ||
                ph.vaddr % ph.align != ph.offset % ph.align)) return -8;
            if (ph.filesz > ph.memsz || ph.offset > size || ph.filesz > size - ph.offset ||
                ph.vaddr < UserMmu::UserBegin || ph.vaddr >= UserMmu::UserEnd ||
                ph.memsz > UserMmu::UserEnd - ph.vaddr || (ph.flags & ~7u)) return -8;
            if (ph.align > 1 && ((ph.align & (ph.align - 1)) ||
                ph.vaddr % ph.align != ph.offset % ph.align)) return -8;
            if (!ph.memsz) continue;
            const auto base = ph.vaddr & ~std::uint64_t(4095);
            const auto length = ph.vaddr - base + ph.memsz;
            const auto mapped = next.memory->MapAnonymous(base, length, 3, true);
            if (mapped < 0) return mapped == -17 ? -95 : mapped;
            if (!next.memory->CopyOut(ph.vaddr, input + ph.offset, static_cast<std::size_t>(ph.filesz))) return -14;
            const unsigned access = ((ph.flags & 4) ? 1u : 0u) | ((ph.flags & 2) ? 2u : 0u);
            const auto protectedResult = next.memory->Protect(base, length, access);
            if (protectedResult < 0) return protectedResult;
            next.segments.push_back({ph.vaddr, ph.memsz, ph.flags});
            const auto tableBytes = std::uint64_t(header.phnum) * sizeof(Program);
            if (header.phoff >= ph.offset && header.phoff - ph.offset <= ph.filesz &&
                tableBytes <= ph.filesz - (header.phoff - ph.offset))
                next.programHeaders = ph.vaddr + header.phoff - ph.offset;
            if ((ph.flags & 1) && header.entry >= ph.vaddr && header.entry - ph.vaddr < ph.filesz)
                hasEntry = true;
        }
        if (!hasEntry) return -8;
        if (hasTls) {
            if (!next.programHeaders) return -95; // runtime must be able to find PT_TLS
            for (unsigned i = 0; i < header.phnum; ++i) {
                Program tls; std::memcpy(&tls, input + header.phoff + i * sizeof(Program), sizeof(tls));
                if (tls.type != 7) continue;
                bool backed = !tls.filesz;
                for (unsigned j = 0; j < header.phnum; ++j) {
                    Program load; std::memcpy(&load, input + header.phoff + j * sizeof(Program), sizeof(load));
                    if (load.type == 1 && (load.flags & 4) && tls.vaddr >= load.vaddr &&
                        tls.vaddr - load.vaddr <= load.filesz && tls.filesz <= load.filesz - (tls.vaddr - load.vaddr) &&
                        tls.offset >= load.offset && tls.offset - load.offset == tls.vaddr - load.vaddr)
                        backed = true;
                }
                if (!backed) return -8;
            }
        }
        next.entry = header.entry;
        next.programHeaderSize = header.phentsize;
        next.programHeaderCount = header.phnum;
        output = std::move(next);
        return 0;
    } catch (const std::bad_alloc&) { return -12; }
}
} }
