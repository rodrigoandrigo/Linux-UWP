/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/diagnostic_log.h"
#include <atomic>
#include <thread>
#include <vector>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do {if(!(x)) {std::fprintf(stderr,"FAIL diagnostic log line %d\n",__LINE__);std::exit(1);}}while(0)
int wmain() {
    using namespace moco::uwp::diagnostics;
    wchar_t folder[MAX_PATH],path[MAX_PATH];CHECK(GetTempPathW(MAX_PATH,folder));CHECK(GetTempFileNameW(folder,L"m6l",0,path));
    CHECK(Open(path,65536));Correlate("m6-log-test");std::atomic<unsigned> callbacks{0};
    SetCallback([&](const std::string& line) {CHECK(line.find("m6-log-test")!=std::string::npos);++callbacks;if(callbacks==1) Emit("nested","callback reentry");});
    Emit("test","quotes \" slash \\ newline\n NUL",30);
    std::vector<std::thread> threads;
    for(unsigned t=0;t<4;++t) threads.emplace_back([] {for(unsigned i=0;i<100;++i) Emit("concurrent",std::string(1024,'x'));});
    for(auto& thread:threads) thread.join();CHECK(Flush());const auto stats=Snapshot();
    CHECK(callbacks==401 && stats.callbacks==401 && stats.records==402 && stats.rotations>0 && !stats.errors);
    SetCallback({});CHECK(Open(nullptr));
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);CHECK(file!=INVALID_HANDLE_VALUE);
    LARGE_INTEGER size{};CHECK(GetFileSizeEx(file,&size) && size.QuadPart>0 && size.QuadPart<=65536);
    std::string data(static_cast<std::size_t>(size.QuadPart),'\0');DWORD read=0;CHECK(ReadFile(file,&data[0],static_cast<DWORD>(data.size()),&read,nullptr) && read==data.size());CloseHandle(file);
    CHECK(data.front()=='{' && data.back()=='\n' && data.find("\"channel\":\"concurrent\"")!=std::string::npos);
    CHECK(DeleteFileW(path));std::puts("PASS: callback/file fanout, callback reentry, concurrent serialization and bounded log rotation");return 0;
}
