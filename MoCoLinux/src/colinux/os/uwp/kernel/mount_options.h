/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <array>
#include <cstring>
namespace moco { namespace uwp { namespace kernel {
// Linux copy_mount_options reads a complete page. LKL usercopy cannot catch
// host page faults, so even a short textual option needs PAGE_SIZE backing.
using MountOptionsPage=std::array<char,4096>;
inline bool CopyMountOptions(MountOptionsPage& page,const char* text) {
    std::size_t size=0;while(size<page.size() && text[size])++size;
    if(size==page.size())return false;
    page.fill(0);std::memcpy(page.data(),text,size);return true;
}
} } }
