#include "../kernel/mount_options.h"
#include <windows.h>
#include <cstdio>
int main(){
    auto memory=static_cast<char*>(VirtualAlloc(nullptr,8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));if(!memory)return 1;
    DWORD previous=0;if(!VirtualProtect(memory+4096,4096,PAGE_NOACCESS,&previous))return 2;
    const char options[]="utf8=1,shortname=mixed,errors=remount-ro";
    auto source=memory+4096-sizeof options;std::memcpy(source,options,sizeof options);
    moco::uwp::kernel::MountOptionsPage page{};
    if(!moco::uwp::kernel::CopyMountOptions(page,source) || std::memcmp(page.data(),options,sizeof options))return 3;
    for(std::size_t i=sizeof options;i<page.size();++i)if(page[i])return 4;
    char oversized[4097];std::memset(oversized,'x',4096);oversized[4096]=0;
    if(moco::uwp::kernel::CopyMountOptions(page,oversized))return 5;
    VirtualFree(memory,0,MEM_RELEASE);std::puts("PASS: mount options at guard-page boundary, zero padding and oversized rejection");return 0;
}
