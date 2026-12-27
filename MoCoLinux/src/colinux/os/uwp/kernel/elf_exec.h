/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../user/native_elf.h"
#include "../user/elf_dynamic.h"
namespace moco { namespace uwp { namespace kernel {
struct ExecImage : ProfiledElf {
    bool dataOnly=false;
    std::vector<std::string> scriptPrefix;
    NativeElfArguments arguments;
};
using GraphicsBundle = std::vector<std::pair<std::string, ExecImage>>;
std::int64_t LoadHostGraphicsBundle(const wchar_t* directory, GraphicsBundle& output);
// Sidecar binds an explicit syscall instruction profile to exact ELF bytes.
// This detects mismatches; it does not authenticate or sandbox executable code.
std::int64_t LoadExecImage(const std::string& path, ExecImage& output);
std::int64_t LoadMappedModule(const std::string&,std::int64_t,ExecImage&);
std::int64_t LoadHostExecPackage(const wchar_t* elfPath, const wchar_t* profilePath, ExecImage& output);
std::int64_t InstallDataFile(const char*,const void*,std::size_t);
std::int64_t InstallBusyboxAliases();
std::int64_t InstallVfsProgram(const std::string& name, const ExecImage& image);
std::int64_t InstallExecImage(const char* path, const void* bytes, std::size_t size,
    const std::uint64_t* sites, std::size_t count,bool fsProfiled=true);
} } }
