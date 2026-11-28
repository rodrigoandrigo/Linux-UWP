/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/native_region.h"
#include "../user/native_image_region.h"
#include "../user/native_mappings.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL native region line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
static bool CpuWrite(void* address)
{
    __try { *static_cast<volatile unsigned char*>(address) = 7; return true; }
    __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
    { return false; }
}
static bool CpuRead(void* address)
{
    __try { const volatile auto value = *static_cast<volatile unsigned char*>(address); (void)value; return true; }
    __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
    { return false; }
}
void TestNativeRegion()
{
    using namespace moco::uwp;
    NativeRegion region;
    CHECK(!region.Allocate(1));
    CHECK(region.Allocate(8192));
    auto original = region.Base();
    CHECK(!region.Allocate(4096, reinterpret_cast<std::uintptr_t>(original)));
    CHECK(region.Base() == original);
    unsigned char buffer[6] = {};
    CHECK(region.Read(4090, buffer, sizeof(buffer)));
    for (auto byte : buffer) CHECK(byte == 0);
    CHECK(region.Protect(4096, 4096, NativeRegion::Access::None));
    CHECK(!region.Read(4095, buffer, 2));
    CHECK(!region.Write(4095, buffer, 2));
    auto secondPage = static_cast<unsigned char*>(region.Base()) + 4096;
    CHECK(!CpuWrite(secondPage));
    CHECK(!CpuRead(secondPage));
    CHECK(region.Protect(4096, 4096, NativeRegion::Access::Read));
    CHECK(!region.Write(4096, buffer, 1));
    CHECK(region.Read(4096, buffer, 1));
    CHECK(!CpuWrite(secondPage));
    CHECK(CpuRead(secondPage));
    CHECK(!region.Protect(1, 4096, NativeRegion::Access::Read));
    CHECK(!region.Read(SIZE_MAX, buffer, 1));
#if defined(_M_X64)
    {
    // Trusted, fixed test routine: mov eax,42; ret. No ELF or Linux code involved.
    const unsigned char code[] = {0xb8, 42, 0, 0, 0, 0xc3};
    CHECK(region.Write(0, code, sizeof(code)));
    CHECK(region.Protect(0, 4096, NativeRegion::Access::ExecuteRead));
    CHECK(!region.Write(0, code, sizeof(code)));
    MEMORY_BASIC_INFORMATION info = {};
    CHECK(VirtualQuery(region.Base(), &info, sizeof(info)));
    CHECK(info.Protect == PAGE_EXECUTE_READ);
    using Routine = int(*)();
    CHECK(reinterpret_cast<Routine>(region.Base())() == 42);
    const unsigned char hidden = 0x5a;
    CHECK(region.Protect(4096, 4096, NativeRegion::Access::ReadWrite));
    CHECK(region.Write(4096, &hidden, 1));
    CHECK(region.Protect(4096, 4096, NativeRegion::Access::None));
    NativeRegion::Image parent;
    CHECK(region.Capture(parent));
    CHECK(parent.address == reinterpret_cast<std::uintptr_t>(original) && parent.bytes[4096] == hidden);
    CHECK(!CpuRead(secondPage) && reinterpret_cast<Routine>(region.Base())() == 42);
    auto child = parent;
    child.bytes[1] = 43;
    NativeRegion collision;
    CHECK(!collision.Restore(parent) && !collision.Base());
    CHECK(reinterpret_cast<Routine>(region.Base())() == 42);
    CHECK(!region.Restore(child) && region.Base() == original);
    region.Reset();
    CHECK(region.Restore(parent) && region.Base() == original);
    CHECK(reinterpret_cast<Routine>(region.Base())() == 42 && !CpuRead(secondPage));
    CHECK(region.Apply(child) && region.Base() == original && reinterpret_cast<Routine>(region.Base())() == 43);
    CHECK(region.Apply(parent) && region.Base() == original && reinterpret_cast<Routine>(region.Base())() == 42);
    CHECK(region.Protect(4096, 4096, NativeRegion::Access::Read));
    CHECK(region.Read(4096, buffer, 1) && buffer[0] == hidden && !CpuWrite(secondPage));
    region.Reset();
    CHECK(region.Restore(child) && region.Base() == original);
    CHECK(reinterpret_cast<Routine>(region.Base())() == 43 && parent.bytes[1] == 42);
    region.Reset();
    auto invalid = parent; invalid.access.clear();
    CHECK(!region.Restore(invalid) && !region.Base());
    invalid = parent; invalid.address += 4096;
    CHECK(!region.Restore(invalid) && !region.Base());
    std::puts("PASS: exact native image banks, RX code execution, PROT_NONE contents and clone independence");
    }
#endif
    region.Reset();
    CHECK(!region.Read(0, buffer, 1));
    {
        NativeMappings memory;
        const auto first = memory.MapAnonymous(0, 12288, 3), second = memory.MapAnonymous(0, 4096, 3);
        CHECK(first > 0 && second > 0);
        const auto a = static_cast<std::uint64_t>(first), b = static_cast<std::uint64_t>(second);
        std::uint64_t value = 123, hidden = 456, readback = 0;
        CHECK(memory.CopyOut(a, &value, sizeof(value)) && memory.CopyOut(a+8192, &hidden, sizeof(hidden)));
        CHECK(memory.CopyOut(a+4096, &hidden, sizeof(hidden)) && memory.Unmap(a+4096, 4096) == 0);
        CHECK(memory.CopyOut(b, &value, sizeof(value)) && memory.Protect(b, 4096, 1) == 0);
        CHECK(memory.Protect(a+8192, 4096, 0) == 0);
        NativeMappings::Image parent;
        CHECK(memory.Capture(parent) == 0 && parent.mappings.size() == 2);
        CHECK(parent.mappings[0].region.bytes[4096] == 0 && parent.mappings[0].present[1] == 0);
        CHECK(!CpuRead(reinterpret_cast<void*>(a+4096)) && !CpuRead(reinterpret_cast<void*>(a+8192)));
        CHECK(memory.Restore(parent) == -16);
        memory.Reset();
        NativeMappings restored;
        auto invalid = parent;
        invalid.mappings.push_back(invalid.mappings[0]);
        CHECK(restored.Restore(invalid) == -22 && !restored.CopyIn(&readback, a, sizeof(readback)));
        invalid = parent; invalid.mappings[0].present[0] = 2;
        CHECK(restored.Restore(invalid) == -22);
        invalid = parent; invalid.mappings[0].region.access[0] = NativeRegion::Access::ExecuteRead;
        CHECK(restored.Restore(invalid) == -22);
        NativeRegion blocker;
        CHECK(blocker.Allocate(4096, static_cast<std::uintptr_t>(b)));
        CHECK(restored.Restore(parent) == -17 && !restored.CopyIn(&readback, a, sizeof(readback)));
        NativeRegion rollbackProbe;
        CHECK(rollbackProbe.Allocate(12288, static_cast<std::uintptr_t>(a))); rollbackProbe.Reset();
        blocker.Reset();
        CHECK(restored.Restore(parent) == 0 && restored.CopyIn(&readback, a, sizeof(readback)) && readback == value);
        CHECK(!restored.CopyOut(b, &value, sizeof(value)) && !CpuWrite(reinterpret_cast<void*>(b)));
        CHECK(restored.Protect(a+4096, 4096, 3) == -12 && !CpuRead(reinterpret_cast<void*>(a+4096)));
        CHECK(restored.Protect(a+8192, 4096, 3) == 0 && restored.CopyIn(&readback, a+8192, sizeof(readback)) && readback == hidden);
        CHECK(restored.Protect(a+8192, 4096, 0) == 0);
        value = 789; CHECK(restored.CopyOut(a, &value, sizeof(value)));
        NativeMappings::Image child;
        CHECK(restored.Capture(child) == 0);
        CHECK(restored.Apply(parent) == 0 && restored.CopyIn(&readback, a, sizeof(readback)) && readback == 123);
        CHECK(restored.Apply(child) == 0 && restored.CopyIn(&readback, a, sizeof(readback)) && readback == 789);
        CHECK(!CpuRead(reinterpret_cast<void*>(a+4096)) && !CpuRead(reinterpret_cast<void*>(a+8192)));
        auto mismatched = child; mismatched.mappings.pop_back();
        CHECK(restored.Apply(mismatched) == -95 && restored.CopyIn(&readback, a, sizeof(readback)) && readback == 789);
        restored.Reset();
        CHECK(restored.Restore(parent) == 0 && restored.CopyIn(&readback, a, sizeof(readback)) && readback == 123);
        restored.Reset();
        CHECK(restored.Restore(child) == 0 && restored.CopyIn(&readback, a, sizeof(readback)) && readback == 789);
        CHECK(!CpuRead(reinterpret_cast<void*>(a+8192)));
        std::puts("PASS: native mapping banks, independent heap state, holes, page protections and all-or-empty collision rollback");
    }
    {
        NativeMappings banks;
        const auto first = banks.MapAnonymous(0,4096,3);
        CHECK(first > 0);
        const auto a=static_cast<std::uint64_t>(first);
        std::uint64_t value=123, actual=0;
        CHECK(banks.CopyOut(a,&value,sizeof(value)));
        NativeMappings::Image parent;
        CHECK(!banks.Capture(parent) && !banks.SwitchBank(parent));
        CHECK(!banks.Unmap(a,4096) && !CpuRead(reinterpret_cast<void*>(a)));
        const auto second=banks.MapAnonymous(0,8192,3);
        CHECK(second > 0 && second != first);
        const auto b=static_cast<std::uint64_t>(second);
        value=456;
        CHECK(banks.CopyOut(b,&value,sizeof(value)) && !banks.Protect(b,8192,1));
        NativeMappings::Image child;
        CHECK(!banks.Capture(child) && child.mappings.size()==1);
        CHECK(!banks.SwitchBank(parent) && banks.CopyIn(&actual,a,sizeof(actual)) && actual==123);
        NativeMappings other;
        const auto c=other.MapAnonymous(0,4096,3), d=other.MapAnonymous(0,4096,3);
        CHECK(c>0 && d>0);
        NativeMappings::Image incoming;
        CHECK(!other.Capture(incoming)); other.Reset();
        NativeRegion incomingBlocker;
        CHECK(incomingBlocker.Allocate(4096,static_cast<std::uintptr_t>(d)));
        CHECK(banks.SwitchBank(incoming)==-17 && banks.CopyIn(&actual,a,sizeof(actual)) && actual==123);
        NativeRegion cleanup;
        CHECK(cleanup.Allocate(4096,static_cast<std::uintptr_t>(c))); cleanup.Reset(); incomingBlocker.Reset();
        CHECK(!CpuRead(reinterpret_cast<void*>(b)) && !banks.CopyIn(&actual,b,sizeof(actual)));
        CHECK(!banks.Apply(child) && banks.CopyIn(&actual,b,sizeof(actual)) && actual==456);
        CHECK(!CpuRead(reinterpret_cast<void*>(a)) && !CpuWrite(reinterpret_cast<void*>(b)));
        auto invalid=parent;
        invalid.mappings[0].region.bytes.resize(8192);
        invalid.mappings[0].region.access.resize(2,NativeRegion::Access::ReadWrite);
        invalid.mappings[0].present.resize(2,1);
        CHECK(banks.SwitchBank(invalid)==-95 && banks.CopyIn(&actual,b,sizeof(actual)) && actual==456);
        NativeMappings::Image empty;
        CHECK(!banks.SwitchBank(empty) && !CpuRead(reinterpret_cast<void*>(a)) && !CpuRead(reinterpret_cast<void*>(b)));
        NativeMappings::Image observed;
        CHECK(!banks.Capture(observed) && observed.mappings.empty());
        CHECK(!banks.SwitchBank(parent) && banks.CopyIn(&actual,a,sizeof(actual)) && actual==123);
        NativeRegion blocker;
        CHECK(blocker.Allocate(4096));
        auto collision=child;
        collision.mappings[0].region.address=reinterpret_cast<std::uintptr_t>(blocker.Base());
        CHECK(banks.SwitchBank(collision)==-17 && banks.CopyIn(&actual,a,sizeof(actual)) && actual==123);
        CHECK(!CpuRead(reinterpret_cast<void*>(b)));
        CHECK(banks.MapAnonymous(b,8192,3,true)==second && banks.CopyIn(&actual,b,sizeof(actual)) && actual==0);
        value=999; CHECK(banks.CopyOut(b,&value,sizeof(value)));
        CHECK(!banks.SwitchBank(child) && banks.CopyIn(&actual,b,sizeof(actual)) && actual==456 && !CpuWrite(reinterpret_cast<void*>(b)));
        std::puts("PASS: differing native mapping banks, retained virtual reservations, inactive CPU faults and failed-switch preservation");
    }
    {
        constexpr std::uintptr_t base=0x38000000;
        NativeImageRegion images;
        CHECK(images.Allocate(131072,base));
        const unsigned char code[]={0xb8,42,0,0,0,0xc3};
        std::uint64_t value=111, actual=0;
        CHECK(images.Write(0,code,sizeof(code)) && images.Write(65536,&value,sizeof(value)));
        CHECK(images.Protect(0,4096,NativeRegion::Access::ExecuteRead));
        NativeRegion::Image parent;
        CHECK(images.Capture(parent));
        auto child=parent; child.address+=65536; child.bytes.resize(65536); child.access.resize(16); child.bytes[1]=43;
        CHECK(images.Apply(child) && !CpuRead(reinterpret_cast<void*>(base)));
        using Routine=int(*)();
        CHECK(reinterpret_cast<Routine>(images.Base())()==43 && !CpuWrite(images.Base()));
        CHECK(images.Apply(parent) && reinterpret_cast<Routine>(images.Base())()==42 &&
            images.Read(65536,&actual,sizeof(actual)) && actual==111);
        auto grown=parent; grown.bytes.resize(262144); grown.access.resize(64,NativeRegion::Access::None);
        grown.bytes[1]=44; grown.access[32]=NativeRegion::Access::ReadWrite;
        value=789; std::memcpy(grown.bytes.data()+131072,&value,sizeof(value));
        NativeRegion blocker;
        CHECK(blocker.Allocate(65536,base+196608));
        CHECK(!images.Apply(grown) && reinterpret_cast<Routine>(images.Base())()==42 &&
            images.Read(65536,&actual,sizeof(actual)) && actual==111);
        NativeRegion cleanup;
        CHECK(cleanup.Allocate(65536,base+131072)); cleanup.Reset(); blocker.Reset();
        CHECK(images.Apply(grown) && reinterpret_cast<Routine>(images.Base())()==44 &&
            images.Read(131072,&actual,sizeof(actual)) && actual==789);
        CHECK(images.Apply(child) && reinterpret_cast<Routine>(images.Base())()==43 &&
            !CpuRead(reinterpret_cast<void*>(base+131072)) && !CpuRead(reinterpret_cast<void*>(base)));
        CHECK(images.Apply(parent) && reinterpret_cast<Routine>(images.Base())()==42 &&
            images.Read(65536,&actual,sizeof(actual)) && actual==111 && !CpuWrite(images.Base()));
        std::puts("PASS: overlapping executable image banks, changed extents, RX execution, retained addresses and collision cleanup");
    }
    {
        NativeMappings banks;
        const auto shared=banks.MapSharedAnonymous(0,8192,3), privateMemory=banks.MapAnonymous(0,4096,3);
        CHECK(shared>0 && privateMemory>0);
        std::uint32_t value=11,actual=0;
        CHECK(banks.CopyOut(shared,&value,4) && banks.CopyOut(privateMemory,&value,4));
        NativeMappings::Image parent; CHECK(!banks.Capture(parent)); auto child=parent;
        auto& inherited=child.mappings[0]; CHECK(inherited.shared);
        inherited.region.access[0]=NativeRegion::Access::Read; inherited.region.access[1]=NativeRegion::Access::None; inherited.present[1]=0;
        value=22; std::memcpy(child.mappings[1].region.bytes.data(),&value,4);
        CHECK(!banks.SwitchBank(child) && banks.CopyIn(&actual,shared,4) && actual==11 && !CpuWrite(reinterpret_cast<void*>(shared)));
        CHECK(!CpuRead(reinterpret_cast<void*>(shared+4096)) && banks.CopyIn(&actual,privateMemory,4) && actual==22);
        CHECK(!banks.SwitchBank(parent)); value=33;
        CHECK(banks.CopyOut(shared,&value,4) && banks.CopyOut(shared+4096,&value,4));
        CHECK(!banks.Capture(parent) && !banks.SwitchBank(child));
        CHECK(banks.CopyIn(&actual,shared,4) && actual==33 && !CpuWrite(reinterpret_cast<void*>(shared)) && !CpuRead(reinterpret_cast<void*>(shared+4096)));
        CHECK(!banks.SwitchBank(parent) && banks.CopyIn(&actual,shared+4096,4) && actual==33);
        CHECK(!banks.Unmap(shared,8192) && banks.MapSharedAnonymous(shared,8192,3,true)==shared);
        value=44; CHECK(banks.CopyOut(shared,&value,4) && !banks.Capture(parent));
        CHECK(parent.mappings[0].shared!=child.mappings[0].shared);
        CHECK(!banks.SwitchBank(child) && banks.CopyIn(&actual,shared,4) && actual==33);
        CHECK(!banks.SwitchBank(parent) && banks.CopyIn(&actual,shared,4) && actual==44);
        auto invalid=parent; invalid.mappings[0].shared=std::make_shared<NativeSharedMapping>(4096);
        CHECK(banks.SwitchBank(invalid)==-22 && banks.CopyIn(&actual,shared,4) && actual==44);
        std::puts("PASS: anonymous shared backing, private banks, CPU page permissions, per-process holes and remap identity");
    }
    std::puts("PASS: native host memory, OS protection, bounds and x64 CPU execution of trusted test routine (desktop only)");
}
