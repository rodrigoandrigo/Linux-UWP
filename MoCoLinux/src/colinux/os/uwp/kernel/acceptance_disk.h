/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <fileapifromapp.h>
#include <string>
namespace moco { namespace uwp {
inline bool AcceptanceDiskExists(const std::wstring& disk) {
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if(!GetFileAttributesExFromAppW(disk.c_str(),GetFileExInfoStandard,&attributes)) return false;
    if(attributes.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {SetLastError(ERROR_DIRECTORY);return false;}
    return true;
}
// Persistence only opens an existing image later in RunLinuxSession. Never
// create, replace, delete or reseed it here, including when it is missing.
inline bool PrepareAcceptanceDisk(const std::wstring& disk,const std::wstring& seed,bool persistence) {
    if(persistence) return AcceptanceDiskExists(disk);
    if(AcceptanceDiskExists(disk) && !DeleteFileFromAppW(disk.c_str())) return false;
    return CopyFileFromAppW(seed.c_str(),disk.c_str(),TRUE)!=FALSE;
}
} }
