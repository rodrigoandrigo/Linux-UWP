/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "lkl_disk.h"
#include <windows.h>
#include <fileapifromapp.h>
namespace moco { namespace uwp { namespace kernel {
// Opt-in image supplied in LocalFolder; never format, create or replace it.
// Writes additionally require the linux-data.writable marker.
inline bool OptionalDataVolume(const std::wstring& local,DataVolume& volume) {
    volume.path=local+L"/linux-data.img";WIN32_FILE_ATTRIBUTE_DATA info{};
    if(!GetFileAttributesExFromAppW(volume.path.c_str(),GetFileExInfoStandard,&info))return false;
    if(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)return false;
    const auto marker=local+L"/linux-data.writable";
    volume.readOnly=!GetFileAttributesExFromAppW(marker.c_str(),GetFileExInfoStandard,&info) || (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY);
    return true;
}
} } }
