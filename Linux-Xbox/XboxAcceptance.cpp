/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "pch.h"
#include "DirectXPage.xaml.h"
#include "AcceptanceDiagnostics.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/kernel_boot.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/native_smoke.h"
#include <cstdio>
#include <array>
#include <thread>
#include <atomic>
#include <chrono>
#include <cstring>
#include <ppltasks.h>
#include "../MoCoLinux/src/colinux/os/uwp/kernel/desktop_probe.h"
using namespace Linux_Xbox;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Core;
using namespace concurrency;
namespace {
bool Write(const std::wstring& path,const std::string& bytes) {
    HANDLE file=CreateFileFromAppW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;DWORD n=0;
    bool result=WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr)!=FALSE && n==bytes.size() && FlushFileBuffers(file);CloseHandle(file);return result;
}
std::string Ascii(Platform::String^ value) {
    std::string out;if(value) for(unsigned i=0;i<value->Length();++i) out+=value->Data()[i]<128?char(value->Data()[i]):'?';return out;
}
bool GpuMatches(const std::wstring& path,const std::vector<std::uint32_t>& pixels) {
    if(pixels.size()!=1280*720) return false;
    HANDLE file=CreateFileFromAppW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    unsigned char header[54]{};DWORD n=0;bool ok=ReadFile(file,header,54,&n,nullptr)!=FALSE && n==54 && header[0]=='B' && header[1]=='M';
    std::int32_t width=0,height=0;std::uint32_t offset=0;std::uint16_t bits=0;
    std::memcpy(&offset,header+10,4);std::memcpy(&width,header+18,4);std::memcpy(&height,header+22,4);std::memcpy(&bits,header+28,2);
    ok=ok && width>0 && width<=8192 && height<0 && height>=-8192 && bits==32 && offset==54;
    const int samples[][2]={{50,80},{560,80},{560,420}};
    if(ok) for(const auto& sample:samples) {
        const auto x=static_cast<unsigned long long>(width)*sample[0]/1280,y=static_cast<unsigned long long>(-height)*sample[1]/720;
        LARGE_INTEGER at;at.QuadPart=offset+(y*width+x)*4;std::uint32_t value=0;
        if(!SetFilePointerEx(file,at,nullptr,FILE_BEGIN) || !ReadFile(file,&value,4,&n,nullptr) || n!=4 ||
            (value&0xffffffu)!=(pixels[sample[1]*1280+sample[0]]&0xffffffu)) ok=false;
    }
    CloseHandle(file);return ok;
}
}
void DirectXPage::OnAcceptanceClick(Platform::Object^,RoutedEventArgs^) {RequestXboxAcceptance(nullptr,false);}
bool DirectXPage::TryQueuedXboxAcceptance() {
    const auto path=std::wstring(Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data())+L"\\linux-xbox-acceptance.txt";
    HANDLE file=CreateFileFromAppW(path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    char bytes[257]{};DWORD n=0;LARGE_INTEGER length{};
    const bool valid=GetFileSizeEx(file,&length) && length.QuadPart>0 && length.QuadPart<=256 && ReadFile(file,bytes,256,&n,nullptr) && n==length.QuadPart;
    CloseHandle(file);if(!DeleteFileFromAppW(path.c_str())) return true;
    const std::string request(bytes,n),prefix="MOCO_XBOX_ACCEPTANCE_V1\n";
    if(!valid || request.compare(0,prefix.size(),prefix)) {moco::uwp::diagnostics::Emit("acceptance","invalid one-shot request");return true;}
    const auto end=request.find('\n',prefix.size());if(end==std::string::npos) return true;
    const auto nonce=request.substr(prefix.size(),end-prefix.size()),phase=request.substr(end+1);
    if(phase!="initial\n" && phase!="persistence\n") return true;
    std::wstring wide(nonce.begin(),nonce.end());RequestXboxAcceptance(ref new Platform::String(wide.c_str()),phase=="persistence\n");return true;
}
void DirectXPage::RequestXboxAcceptance(Platform::String^ requestNonce,bool persistence) {
    if(!sessionButton->IsEnabled || !m_main) return;
    std::string nonce=Ascii(requestNonce);
    if(!requestNonce) {GUID id{};wchar_t text[40]{};if(FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,text,40)) return;for(unsigned i=1;i<37;++i) nonce+=char(text[i]);}
    if(nonce.empty() || nonce.size()>80) return;
    for(unsigned char c:nonce) if(!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='-')) return;
    sessionButton->IsEnabled=false;acceptanceButton->IsEnabled=false;nativeSmokeButton->IsEnabled=false;kernelBootButton->IsEnabled=false;
    waylandButton->IsEnabled=false;terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;
    m_scriptedInput=true;m_acceptanceActive=true;acceptanceStatus->Text="M6 em execução; dados de teste isolados em LocalFolder.";
    m_terminalTimer=ref new DispatcherTimer();m_terminalTimer->Interval=Windows::Foundation::TimeSpan{1000000};
    m_terminalTimer->Tick+=ref new Windows::Foundation::EventHandler<Platform::Object^>(this,&DirectXPage::OnTerminalTick);m_terminalTimer->Start();
    auto page=this;auto dispatcher=Dispatcher;
    Windows::System::Threading::ThreadPool::RunAsync(ref new Windows::System::Threading::WorkItemHandler([page,dispatcher,nonce,persistence](Windows::Foundation::IAsyncAction^) {
        using namespace moco::uwp;namespace log=moco::uwp::diagnostics;
        const std::wstring local=Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data();
        const std::wstring package=Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data();
        log::Correlate(nonce);log::Emit("acceptance",persistence?"M6 persistence begin":"M6 initial begin");
        const unsigned lifecycle=DiagnosticUi().lifecycle.load();
        const bool fs=IsProcessorFeaturePresent(PF_RDWRFSGSBASE_AVAILABLE)!=FALSE;
        bool smoke=false,gpu=false;int status=1;kernel::KernelBootResult result;
        unsigned long long memoryBefore=0,limitBefore=0,memoryAfter=0,limitAfter=0;std::string family="unknown";
        try {
            family=Ascii(Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily);
            memoryBefore=Windows::System::MemoryManager::AppMemoryUsage;limitBefore=Windows::System::MemoryManager::AppMemoryUsageLimit;
            log::Emit("resources","device="+family+"; memory="+std::to_string(memoryBefore)+"; limit="+std::to_string(limitBefore)+"; fsgsbase="+std::to_string(fs));
            auto& devices=page->m_main->GetGuestDevices();
            if(fs) {const auto native=RunNativeSmoke(devices);smoke=!native.status && native.exitCode==37 && RunNativeMemoryBankProbe() && RunNativeImageBankProbe();}
            log::Emit("preflight",smoke?"native execution and memory/image banks PASS":"native execution/banks unavailable or failed");
            const auto disk=local+L"\\linux-home-acceptance.img";
            bool prepared=smoke;
            if(prepared && !persistence) {
                WIN32_FILE_ATTRIBUTE_DATA attributes{};
                const bool existing=GetFileAttributesExFromAppW(disk.c_str(),GetFileExInfoStandard,&attributes)!=FALSE;
                if(existing && !DeleteFileFromAppW(disk.c_str())) prepared=false;
                if(prepared) prepared=CopyFileFromAppW((package+L"\\Assets\\LinuxHomeSeed.img").c_str(),disk.c_str(),TRUE)!=FALSE;
            } else if(prepared) {WIN32_FILE_ATTRIBUTE_DATA attributes{};prepared=GetFileAttributesExFromAppW(disk.c_str(),GetFileExInfoStandard,&attributes)!=FALSE;}
            if(prepared) {
                std::array<std::wstring,8> values={L"acceptance",persistence?L"desktop-verify":L"desktop",disk,package+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1",
                    package+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1.moco",package+L"\\Assets\\LinuxGraphics",local+L"\\m6-framebuffer.bgra",package+L"\\Assets\\LinuxUserspace\\busybox.elf"};
                std::array<wchar_t*,8> args{};for(unsigned i=0;i<8;++i) args[i]=const_cast<wchar_t*>(values[i].c_str());
                DesktopProbeOptions options;options.devices=&devices;options.result=&result;
                options.capture=[page,local,&gpu](const std::vector<std::uint32_t>& pixels) {
                    const auto file=local+L"\\m6-gpu.bmp";
                    gpu=SUCCEEDED(page->m_main->ExportRenderedFrame(file.c_str())) && GpuMatches(file,pixels);
                    log::Emit("presentation",gpu?"GPU readback PASS":"GPU readback FAIL");return gpu;
                };
                status=DesktopProbe(8,args.data(),options);
            }
            memoryAfter=Windows::System::MemoryManager::AppMemoryUsage;limitAfter=Windows::System::MemoryManager::AppMemoryUsageLimit;
        }catch(Platform::Exception^ error) {log::Emit("acceptance","WinRT failure HRESULT="+std::to_string(error->HResult));}
        catch(...) {log::Emit("acceptance","native acceptance exception");}
        const bool stable=lifecycle==DiagnosticUi().lifecycle.load();
        log::Emit("acceptance","driver status="+std::to_string(status));log::Flush();const auto stats=log::Snapshot();
        const bool passed=!status && smoke && gpu && stable && stats.callbacks>0 && stats.errors==0 && limitBefore>0 && limitAfter>0 && memoryBefore>0 && memoryAfter>0 && memoryBefore<=limitBefore && memoryAfter<=limitAfter;
        const auto boolean=[](bool value) {return value?"true":"false";};
        std::string report="{\"schema\":\"moco-xbox-acceptance-v1\",\"nonce\":"+log::Json(nonce)+",\"phase\":"+log::Json(persistence?"persistence":"initial")+
            ",\"complete\":true,\"deviceFamily\":"+log::Json(family)+",\"functionalPassed\":"+boolean(passed)+",\"hardwareFunctionalPassed\":"+boolean(passed && family=="Windows.Xbox")+
            ",\"acceptanceComplete\":false,\"gpuPassed\":"+boolean(gpu)+",\"smokePassed\":"+boolean(smoke)+",\"fsgsbase\":"+boolean(fs)+",\"lifecycleStable\":"+boolean(stable)+
            ",\"memoryBefore\":"+std::to_string(memoryBefore)+",\"memoryAfter\":"+std::to_string(memoryAfter)+",\"memoryLimitBefore\":"+std::to_string(limitBefore)+",\"memoryLimitAfter\":"+std::to_string(limitAfter)+
            ",\"vmPeakSnapshotBytes\":"+std::to_string(result.vmPeakSnapshotBytes)+",\"kernelStatus\":"+std::to_string(result.status)+",\"terminalExit\":"+std::to_string(result.terminalExit)+
            ",\"halt\":"+std::to_string(result.halt)+",\"mount\":"+std::to_string(result.mount)+",\"unmount\":"+std::to_string(result.unmount)+",\"sync\":"+std::to_string(result.diskSync)+",\"flush\":"+std::to_string(result.diskFlush)+
            ",\"logRecords\":"+std::to_string(stats.records)+",\"logCallbacks\":"+std::to_string(stats.callbacks)+",\"logErrors\":"+std::to_string(stats.errors)+
            ",\"logFile\":\"linux-runtime.jsonl\",\"manualGates\":[\"suspend-resume\",\"memory-pressure\",\"long-soak\",\"physical-input\"]}\n";
        const bool saved=Write(local+L"\\m6-acceptance.json",report);
        log::Emit("acceptance",saved?"M6 report persisted":"M6 report write FAILED");log::Flush();
        const auto message=passed && saved?L"M6 funcional concluída. Aceitação final depende dos testes manuais no Xbox.":L"M6 falhou. Consulte m6-acceptance.json e linux-runtime.jsonl em LocalFolder.";
        dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,message]() {page->acceptanceStatus->Text=ref new Platform::String(message);}));
    }));
}
