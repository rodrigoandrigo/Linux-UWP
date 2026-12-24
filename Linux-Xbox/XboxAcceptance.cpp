/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "pch.h"
#include "DirectXPage.xaml.h"
#include "AcceptanceDiagnostics.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/kernel_boot.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/native_smoke.h"
#include <cstdio>
#include "../MoCoLinux/src/colinux/os/uwp/user/framebuffer_readback.h"
#include <array>
#include <thread>
#include <atomic>
#include <chrono>
#include <cstring>
#include <ppltasks.h>
#include "../MoCoLinux/src/colinux/os/uwp/kernel/desktop_probe.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/m7_probe.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/acceptance_disk.h"
using namespace Linux_Xbox;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Core;
using namespace concurrency;
namespace {
bool Write(const std::wstring& path,const std::string& bytes) {
    const auto temporary=path+L".tmp";
    HANDLE file=CreateFileFromAppW(temporary.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;DWORD n=0;
    bool result=WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr)!=FALSE && n==bytes.size() && FlushFileBuffers(file);CloseHandle(file);
    if(!result) return false;
    if(ReplaceFileFromAppW(path.c_str(),temporary.c_str(),nullptr,0,nullptr,nullptr)) return true;
    return GetLastError()==ERROR_FILE_NOT_FOUND && MoveFileFromAppW(temporary.c_str(),path.c_str())!=FALSE;
}
std::string Ascii(Platform::String^ value) {
    std::string out;if(value) for(unsigned i=0;i<value->Length();++i) out+=value->Data()[i]<128?char(value->Data()[i]):'?';return out;
}
}
void DirectXPage::OnAcceptanceClick(Platform::Object^,RoutedEventArgs^) {RequestXboxAcceptance(nullptr,false);}
void DirectXPage::OnAcceptancePersistenceClick(Platform::Object^,RoutedEventArgs^) {
    if(!sessionButton->IsEnabled || !m_main) return;
    const auto disk=std::wstring(Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data())+L"\\linux-home-acceptance.img";
    if(!moco::uwp::AcceptanceDiskExists(disk)) {
        const auto error=GetLastError();
        acceptanceStatus->Text="M6 persistência indisponível: conclua a M6 inicial e reinicie o app. O disco de aceitação existente é necessário.";
        moco::uwp::diagnostics::Emit("acceptance","M6 persistence rejected: existing acceptance image required; error="+std::to_string(error));
        return;
    }
    RequestXboxAcceptance(nullptr,true);
}
void DirectXPage::OnM7Click(Platform::Object^,RoutedEventArgs^) {RequestM7Probe();}
void DirectXPage::RequestM7Probe() {
    if(!sessionButton->IsEnabled || !m_main) return;
    sessionButton->IsEnabled=false;acceptanceButton->IsEnabled=false;acceptancePersistenceButton->IsEnabled=false;m7Button->IsEnabled=false;
    nativeSmokeButton->IsEnabled=false;kernelBootButton->IsEnabled=false;waylandButton->IsEnabled=false;
    terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;m_scriptedInput=true;m_acceptanceActive=true;
    acceptanceStatus->Text="M7 em execução. Reinicie o app antes de outra sessão Linux.";
    m_terminalTimer=ref new DispatcherTimer();m_terminalTimer->Interval=Windows::Foundation::TimeSpan{1000000};
    m_terminalTimer->Tick+=ref new Windows::Foundation::EventHandler<Platform::Object^>(this,&DirectXPage::OnTerminalTick);m_terminalTimer->Start();
    auto page=this;auto dispatcher=Dispatcher;
    Windows::System::Threading::ThreadPool::RunAsync(ref new Windows::System::Threading::WorkItemHandler([page,dispatcher](Windows::Foundation::IAsyncAction^) {
        using namespace moco::uwp;namespace log=moco::uwp::diagnostics;
        const std::wstring local=Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data();
        const std::wstring package=Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data();
        GUID id{};wchar_t idText[40]{};std::string nonce;
        if(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id,idText,40)) for(unsigned i=1;i<37;++i) nonce+=char(idText[i]);
        log::Correlate(nonce);log::Emit("m7","M7 begin; isolated scratch image; one boot per process");
        kernel::M7Result result;bool saved=false;const unsigned lifecycle=DiagnosticUi().lifecycle.load();
        std::string family="unknown";
        auto save=[&](const kernel::M7Result& value) {saved=Write(local+L"\\m7-probe.json",value.Json(nonce,family));log::Flush();};
        save(result);
        try {
            family=Ascii(Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily);
            const auto disk=local+L"\\linux-home-m7.img";
            // Overwrite only M7's disposable disk, never the desktop or acceptance disk.
            if(!CopyFileFromAppW((package+L"\\Assets\\LinuxHomeSeed.img").c_str(),disk.c_str(),FALSE)) {
                result.complete=true;result.error="M7 scratch disk preparation failed";save(result);
            } else {
                result=kernel::RunM7Probe(page->m_main->GetGuestDevices(),disk,package+L"\\Assets\\LinuxM7",
                    package+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1",save);
                if(lifecycle!=DiagnosticUi().lifecycle.load()) {result.passed=false;result.error="lifecycle changed during M7; repeat in fresh process";}
                const auto stats=log::Snapshot();if(!stats.callbacks || stats.errors) {result.passed=false;result.error="diagnostic delivery failed";}
                save(result);
            }
        } catch(Platform::Exception^ error) {result.complete=true;result.passed=false;result.error="WinRT HRESULT="+std::to_string(error->HResult);save(result);}
        catch(...) {result.complete=true;result.passed=false;result.error="M7 host exception";save(result);}
        log::Emit("m7",saved?"M7 report persisted in LocalFolder":"M7 report write FAILED");log::Flush();
        const bool passed=result.passed && saved;
        dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,passed]() {
            page->acceptanceStatus->Text=passed?"M7 passou. Consulte m7-probe.json; reinicie para validar M6.":"M7 não passou. Consulte m7-probe.json e linux-runtime.jsonl em LocalFolder.";
        }));
    }));
}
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
    sessionButton->IsEnabled=false;acceptanceButton->IsEnabled=false;acceptancePersistenceButton->IsEnabled=false;m7Button->IsEnabled=false;nativeSmokeButton->IsEnabled=false;kernelBootButton->IsEnabled=false;
    waylandButton->IsEnabled=false;terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;
    m_scriptedInput=true;m_acceptanceActive=true;
    acceptanceStatus->Text=persistence?"M6 persistência em execução; verificando os dados do disco de aceitação existente.":"M6 inicial em execução; preparando o disco de aceitação de teste.";
    m_terminalTimer=ref new DispatcherTimer();m_terminalTimer->Interval=Windows::Foundation::TimeSpan{1000000};
    m_terminalTimer->Tick+=ref new Windows::Foundation::EventHandler<Platform::Object^>(this,&DirectXPage::OnTerminalTick);m_terminalTimer->Start();
    auto page=this;auto dispatcher=Dispatcher;
    Windows::System::Threading::ThreadPool::RunAsync(ref new Windows::System::Threading::WorkItemHandler([page,dispatcher,nonce,persistence](Windows::Foundation::IAsyncAction^) {
        using namespace moco::uwp;namespace log=moco::uwp::diagnostics;
        const std::wstring local=Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data();
        const std::wstring package=Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data();
        log::Correlate(nonce);log::Emit("acceptance",persistence?"M6 persistence begin":"M6 initial begin");
        const unsigned lifecycle=DiagnosticUi().lifecycle.load();
        const auto fsProbe=ProbeNativeFs();const bool fs=fsProbe.available;const bool nativeTls=RuntimeUsesNativeFs();
        log::Emit("cpuid","{"+FsProbeMetadataJson(fsProbe)+"}");
        bool smoke=false,gpu=false,smokeExecuted=false,kernelExecuted=false;int status=1;kernel::KernelBootResult result;
        unsigned long long memoryBefore=0,limitBefore=0,memoryAfter=0,limitAfter=0;std::string family="unknown";
        try {
            family=Ascii(Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily);
            memoryBefore=Windows::System::MemoryManager::AppMemoryUsage;limitBefore=Windows::System::MemoryManager::AppMemoryUsageLimit;
            log::Emit("resources","device="+family+"; memory="+std::to_string(memoryBefore)+"; limit="+std::to_string(limitBefore)+"; fsgsbase="+std::to_string(fs));
            auto& devices=page->m_main->GetGuestDevices();
            {smokeExecuted=true;const auto native=RunNativeSmoke(devices);smoke=!native.status && native.exitCode==37 && RunNativeMemoryBankProbe() && RunNativeImageBankProbe();}
            log::Emit("preflight",smoke?"native execution and memory/image banks PASS":"native execution/banks unavailable or failed");
            const auto disk=local+L"\\linux-home-acceptance.img";
            const bool prepared=smoke && PrepareAcceptanceDisk(disk,package+L"\\Assets\\LinuxHomeSeed.img",persistence);
            if(prepared) {
                std::array<std::wstring,8> values={L"acceptance",persistence?L"desktop-verify":L"desktop",disk,package+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1",
                    package+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1.moco",package+L"\\Assets\\LinuxGraphics",local+L"\\m6-framebuffer.bgra",package+L"\\Assets\\LinuxUserspace\\busybox.elf"};
                std::array<wchar_t*,8> args{};for(unsigned i=0;i<8;++i) args[i]=const_cast<wchar_t*>(values[i].c_str());
                DesktopProbeOptions options;options.devices=&devices;options.result=&result;
                options.capture=[page,local,&gpu](const std::vector<std::uint32_t>& pixels) {
                    const auto file=local+L"\\m6-gpu.bmp";
                    const auto hr=page->m_main->ExportRenderedFrame(file.c_str());std::string detail;
                    gpu=SUCCEEDED(hr) && GpuFrameMatches(file.c_str(),pixels,&detail);
                    log::Emit("presentation","capture HRESULT="+std::to_string(hr)+"; "+detail);
                    log::Emit("presentation",gpu?"GPU readback PASS":"GPU readback FAIL");return gpu;
                };
                kernelExecuted=true;status=DesktopProbe(8,args.data(),options);
            }
            memoryAfter=Windows::System::MemoryManager::AppMemoryUsage;limitAfter=Windows::System::MemoryManager::AppMemoryUsageLimit;
        }catch(Platform::Exception^ error) {log::Emit("acceptance","WinRT failure HRESULT="+std::to_string(error->HResult));}
        catch(...) {log::Emit("acceptance","native acceptance exception");}
        const bool stable=lifecycle==DiagnosticUi().lifecycle.load();
        log::Emit("acceptance","driver status="+std::to_string(status));log::Flush();const auto stats=log::Snapshot();
        const bool passed=!status && smoke && gpu && (nativeTls || result.softwareTlsInstructions>0) && stable && stats.callbacks>0 && stats.errors==0 && limitBefore>0 && limitAfter>0 && memoryBefore>0 && memoryAfter>0 && memoryBefore<=limitBefore && memoryAfter<=limitAfter;
        const auto boolean=[](bool value) {return value?"true":"false";};
        std::string report="{\"runtimeVersion\":\"M8\",\"schema\":\"moco-xbox-acceptance-v1\","+FsProbeMetadataJson(fsProbe)+",\"nonce\":"+log::Json(nonce)+",\"phase\":"+log::Json(persistence?"persistence":"initial")+
            ",\"complete\":true,\"deviceFamily\":"+log::Json(family)+",\"functionalPassed\":"+boolean(passed)+",\"hardwareFunctionalPassed\":"+boolean(passed && family=="Windows.Xbox")+
            ",\"acceptanceComplete\":false,\"gpuPassed\":"+boolean(gpu)+",\"smokePassed\":"+boolean(smoke)+",\"fsgsbase\":"+boolean(fs)+",\"osReportedFs\":"+boolean(fsProbe.osReported)+
            ",\"cpuSupportedFs\":"+boolean(fsProbe.cpuSupported)+",\"fsAttempted\":"+boolean(fsProbe.attempted)+",\"fsException\":"+std::to_string(fsProbe.exception)+",\"fsRestored\":"+boolean(fsProbe.restored)+
            ",\"fsEffective\":"+boolean(fs)+",\"smokeExecuted\":"+boolean(smokeExecuted)+",\"kernelExecuted\":"+boolean(kernelExecuted)+",\"lifecycleStable\":"+boolean(stable)+
            ",\"memoryBefore\":"+std::to_string(memoryBefore)+",\"memoryAfter\":"+std::to_string(memoryAfter)+",\"memoryLimitBefore\":"+std::to_string(limitBefore)+",\"memoryLimitAfter\":"+std::to_string(limitAfter)+
            ",\"tlsBackend\":"+log::Json(nativeTls?"native":"software")+",\"softwareTlsInstructions\":"+std::to_string(result.softwareTlsInstructions)+",\"vmPeakSnapshotBytes\":"+std::to_string(result.vmPeakSnapshotBytes)+",\"kernelStatus\":"+std::to_string(result.status)+",\"terminalExit\":"+std::to_string(result.terminalExit)+
            ",\"halt\":"+std::to_string(result.halt)+",\"mount\":"+std::to_string(result.mount)+",\"unmount\":"+std::to_string(result.unmount)+",\"sync\":"+std::to_string(result.diskSync)+",\"flush\":"+std::to_string(result.diskFlush)+
            ",\"logRecords\":"+std::to_string(stats.records)+",\"logCallbacks\":"+std::to_string(stats.callbacks)+",\"logErrors\":"+std::to_string(stats.errors)+
            ",\"logFile\":\"linux-runtime.jsonl\",\"manualGates\":[\"suspend-resume\",\"memory-pressure\",\"long-soak\",\"physical-input\"]}\n";
        const bool saved=Write(local+L"\\m6-acceptance.json",report);
        log::Emit("acceptance",saved?"M6 report persisted":"M6 report write FAILED");log::Flush();
        const auto message=passed && saved?
            (persistence?L"M6 persistência concluída. Aceitação final depende dos testes manuais no Xbox.":L"M6 inicial concluída. Feche e reabra o app; depois escolha Validar M6 persistência."):
            L"M6 falhou. Consulte m6-acceptance.json e linux-runtime.jsonl em LocalFolder.";
        dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,message]() {page->acceptanceStatus->Text=ref new Platform::String(message);}));
    }));
}
