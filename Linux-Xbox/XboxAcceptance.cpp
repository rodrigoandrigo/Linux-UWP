/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "pch.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/optional_data_volume.h"
#include "DirectXPage.xaml.h"
#include "AcceptanceDiagnostics.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/elf32_probe.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/m41_probe.h"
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
#include <future>
#include "../MoCoLinux/src/colinux/os/uwp/kernel/desktop_probe.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/desktop_recovery.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/m7_probe.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/acceptance_disk.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/dashboard_collection.h"
using namespace Linux_Xbox;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Core;
using namespace concurrency;
namespace {
bool Write(const std::wstring& path,const std::string& bytes) {
    return moco::uwp::diagnostics::WriteAtomic(path,bytes);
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
        acceptanceStatus->Text=L"M6 persistência indisponível: conclua a M6 inicial e reinicie o app. O disco de aceitação existente é necessário.";
        moco::uwp::diagnostics::Emit("acceptance","M6 persistence rejected: existing acceptance image required; error="+std::to_string(error));
        return;
    }
    RequestXboxAcceptance(nullptr,true);
}
void DirectXPage::OnM7Click(Platform::Object^,RoutedEventArgs^) {RequestM7Probe();}
void DirectXPage::OnLifecycleAcceptanceClick(Platform::Object^,RoutedEventArgs^) {RequestLifecycleAcceptance();}
void DirectXPage::OnRecoveryClick(Platform::Object^,RoutedEventArgs^) {RequestSessionRecovery();}
void DirectXPage::TryAutomaticRecovery() {
    if(!sessionButton->IsEnabled || !m_main)return;
    const auto disk=std::wstring(Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data())+L"\\linux-home-m9.img";
    if(moco::uwp::AcceptanceDiskExists(disk))RequestSessionRecovery();
}
void DirectXPage::RequestSessionRecovery() {
    if(!sessionButton->IsEnabled || !m_main)return;
    using namespace moco::uwp;
    const std::wstring local=Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data();
    const std::wstring package=Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data();
    const auto disk=local+L"\\linux-home-m9.img";
    if(!PrepareAcceptanceDisk(disk,L"",true)) {
        acceptanceStatus->Text=L"Recuperação indisponível: o disco M9 existente é necessário. Nenhum disco foi criado.";return;
    }
    sessionButton->IsEnabled=false;recoveryButton->IsEnabled=false;lifecycleAcceptanceButton->IsEnabled=false;
    acceptanceButton->IsEnabled=false;acceptancePersistenceButton->IsEnabled=false;m7Button->IsEnabled=false;
    nativeSmokeButton->IsEnabled=false;kernelBootButton->IsEnabled=false;waylandButton->IsEnabled=false;
    terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;m_scriptedInput=true;m_acceptanceActive=true;
    m_lifecycleAcceptance.reset();m_controlsHiddenForInteraction=false;
    terminalPanel->Visibility=Windows::UI::Xaml::Visibility::Visible;diagnosticPanel->Visibility=Windows::UI::Xaml::Visibility::Collapsed;
    acceptanceStatus->Text=L"M9.5: recuperando aplicativos, preferências e rascunho no disco existente...";
    m_terminalTimer=ref new DispatcherTimer();m_terminalTimer->Interval=Windows::Foundation::TimeSpan{1000000};
    m_terminalTimer->Tick+=ref new Windows::Foundation::EventHandler<Platform::Object^>(this,&DirectXPage::OnTerminalTick);m_terminalTimer->Start();
    auto page=this;auto dispatcher=Dispatcher;const auto reportPath=DiagnosticUi().recoveryPath;
    const auto trace=SharedProcessDiagnostics();const auto previous=trace?trace->State().previous.runId:std::string();
    const auto family=Ascii(Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily);
    Windows::System::Threading::ThreadPool::RunAsync(ref new Windows::System::Threading::WorkItemHandler([page,dispatcher,local,package,disk,reportPath,previous,family](Windows::Foundation::IAsyncAction^) {
        auto publish=[=](const DesktopRecoveryResult& result) {
            const bool saved=Write(reportPath,result.Json(previous,family,true));
            if(result.complete)dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,result,saved] {
                page->m_scriptedInput=false;
                page->terminalCommand->IsEnabled=true;page->terminalSend->IsEnabled=true;page->waylandButton->IsEnabled=true;
                page->acceptanceStatus->Text=result.passed && saved?L"M9.5: sessão recuperada em novo processo. Disco e documento salvo preservados; rascunho restaurado no editor. Relatório: m9-recovery.json.":L"M9.5 incompleta. Dados preservados; consulte m9-recovery.json e linux-runtime.jsonl.";
                if(result.passed && saved)page->EnterInteractiveDesktop();
            }));
            return saved;
        };
        try {
            std::array<std::wstring,8> values={L"recovery",L"desktop-recover",disk,package+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1",package+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1.moco",package+L"\\Assets\\LinuxGraphics",local+L"\\m95-framebuffer.bgra",package+L"\\Assets\\LinuxUserspace\\busybox.elf"};
            std::array<wchar_t*,8> args{};for(unsigned i=0;i<8;++i)args[i]=const_cast<wchar_t*>(values[i].c_str());
            DesktopRecoveryOptions options;options.devices=&page->m_main->GetGuestDevices();options.publish=publish;
            options.devices->SetExternalStorage(moco::uwp::CreateRemovableStorage());
            moco::uwp::kernel::DataVolume data;if(moco::uwp::kernel::OptionalDataVolume(local,data))options.dataVolume=&data;
            options.consoleOutput=[page,dispatcher](const std::string& bytes) {
                dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,bytes] {
                    page->m_consoleSession.Observe(bytes);page->m_terminalTranscript+=page->m_consoleDecoder.Feed(bytes);
                    if(page->m_terminalTranscript.size()>32768)page->m_terminalTranscript.erase(0,page->m_terminalTranscript.size()-32768);
                    page->terminalOutput->Text=ref new Platform::String(page->m_terminalTranscript.c_str());
                }));
            };
            options.capture=[page,local](const std::vector<std::uint32_t>& pixels) {
                const auto path=local+L"\\m95-gpu.bmp";std::string detail;
                const auto hr=page->m_main->ExportRenderedFrame(path.c_str());
                const bool passed=SUCCEEDED(hr) && GpuFrameMatches(path.c_str(),pixels,&detail);
                diagnostics::Emit("recovery",std::string("M9.5 GPU ")+(passed?"PASS; ":"FAIL; ")+detail);return passed;
            };
            DesktopRecovery(8,args.data(),options);
        }catch(...) {DesktopRecoveryResult failed;failed.complete=true;failed.existingDisk=true;failed.error="M9.5 recovery host exception";publish(failed);}
    }));
}
void DirectXPage::OnCancelDashboardClick(Platform::Object^,RoutedEventArgs^) {
    if(m_lifecycleAcceptance && m_lifecycleAcceptance->CancelWait()) {
        cancelDashboardButton->IsEnabled=false;dashboardDepartureButton->IsEnabled=false;
        acceptanceStatus->Text=L"Espera cancelada sem aprovação da M9. Desktop e Terminal liberados. Mostrar controles permite coletar os relatórios.";
        EnterInteractiveDesktop();moco::uwp::TraceProcess("functional.wait.cancelled","interactive desktop; no acceptance approval");
    }
}
void DirectXPage::OnDashboardDepartureClick(Platform::Object^,RoutedEventArgs^) {
    const auto& trace=moco::uwp::SharedProcessDiagnostics();
    if(trace && trace->PrepareDashboard()) {
        dashboardDepartureButton->IsEnabled=false;
        acceptanceStatus->Text=L"Ida registrada. Abra o dashboard sem encerrar o app. Ao voltar, escolha Confirmar retorno e coletar, mesmo se houver nova abertura.";
    }
}
void DirectXPage::OnDashboardReturnClick(Platform::Object^,RoutedEventArgs^) {
    auto trace=moco::uwp::SharedProcessDiagnostics();if(!trace)return;
    trace->ConfirmDashboardReturn();dashboardReturnButton->IsEnabled=false;m_dashboardCollectionShown=true;
    acceptanceStatus->Text=L"Retorno registrado. Coletando os relatórios atuais e da execução anterior...";
    const std::wstring local=Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data();
    const auto folder=local+L"\\m9-collection-"+std::to_wstring(GetTickCount64());
    auto page=this;auto dispatcher=Dispatcher;auto acceptance=m_lifecycleAcceptance;
    Windows::System::Threading::ThreadPool::RunAsync(ref new Windows::System::Threading::WorkItemHandler([page,dispatcher,trace,local,folder,acceptance](Windows::Foundation::IAsyncAction^) {
        bool copied=false;
        try {
            for(unsigned i=0;acceptance && i<120;++i) {const auto phase=acceptance->State();if(phase.complete || phase.phase!="verifying")break;std::this_thread::sleep_for(std::chrono::milliseconds(100));}
            trace->Step("collection.begin");copied=moco::uwp::CollectDashboard(local,folder,*trace);trace->Step(copied?"collection.complete":"collection.failed");
        }catch(...) {trace->Step("collection.exception");}
        dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,copied,folder]() {
            page->dashboardReturnButton->IsEnabled=true;
            page->acceptanceStatus->Text=ref new Platform::String(((copied?L"Coleta salva em ":L"Coleta incompleta; consulte ")+folder).c_str());
        }));
    }));
}
void DirectXPage::RequestLifecycleAcceptance() {
    if(!sessionButton->IsEnabled || !m_main) return;
    using namespace moco::uwp;
    m_dashboardCollectionShown=false;
    const std::wstring local=Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data();
    const std::wstring package=Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data();
    if(AcceptanceDiskExists(local+L"\\linux-home-m9.img")) {
        acceptanceStatus->Text=L"O disco M9 já existe. Use Recuperar sessão M9 existente para preservar seus dados.";return;
    }
    GUID id{};wchar_t text[40]{};if(FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,text,40)) return;
    std::string nonce;for(unsigned i=1;i<37;++i) nonce+=char(text[i]);
    diagnostics::Correlate(nonce);
    const auto reportPath=DiagnosticUi().acceptancePath;
    m_lifecycleAcceptance=std::make_shared<LifecycleAcceptance>(nonce,Ascii(Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily),true,
        [reportPath](const std::string& json) {return Write(reportPath,json);});
    m_lifecycleAcceptance->BeginFunctional();m_controlsHiddenForInteraction=false;
    sessionButton->IsEnabled=false;lifecycleAcceptanceButton->IsEnabled=false;acceptanceButton->IsEnabled=false;acceptancePersistenceButton->IsEnabled=false;
    m7Button->IsEnabled=false;nativeSmokeButton->IsEnabled=false;kernelBootButton->IsEnabled=false;waylandButton->IsEnabled=false;
    terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;m_scriptedInput=true;m_acceptanceActive=true;
    terminalPanel->Visibility=Windows::UI::Xaml::Visibility::Visible;diagnosticPanel->Visibility=Windows::UI::Xaml::Visibility::Collapsed;
    acceptanceStatus->Text=L"M9.4 iniciando verificação funcional por etapas. Aguarde a liberação da espera pelo dashboard.";
    m_terminalTimer=ref new DispatcherTimer();m_terminalTimer->Interval=Windows::Foundation::TimeSpan{1000000};
    m_terminalTimer->Tick+=ref new Windows::Foundation::EventHandler<Platform::Object^>(this,&DirectXPage::OnTerminalTick);m_terminalTimer->Start();
    auto page=this;auto acceptance=m_lifecycleAcceptance;auto dispatcher=Dispatcher;
    Windows::System::Threading::ThreadPool::RunAsync(ref new Windows::System::Threading::WorkItemHandler([page,local,package,acceptance,dispatcher](Windows::Foundation::IAsyncAction^) {
        try {
            // First-use only: never replace an existing M9 session disk.
            const auto disk=local+L"\\linux-home-m9.img";
            if(!CopyFileFromAppW((package+L"\\Assets\\LinuxHomeSeed.img").c_str(),disk.c_str(),TRUE)) {acceptance->Fail("M9 scratch disk preparation failed");return;}
            std::array<std::wstring,8> values={L"acceptance",L"desktop-controlled",disk,package+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1",
                package+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1.moco",package+L"\\Assets\\LinuxGraphics",local+L"\\m9-framebuffer.bgra",package+L"\\Assets\\LinuxUserspace\\busybox.elf"};
            std::array<wchar_t*,8> args{};for(unsigned i=0;i<8;++i) args[i]=const_cast<wchar_t*>(values[i].c_str());
            DesktopProbeOptions options;options.devices=&page->m_main->GetGuestDevices();options.lifecycleCycles=1;options.controlledLifecycle=acceptance.get();options.interactiveLaunch=true;
            options.consoleOutput=[page,dispatcher](const std::string& bytes) {
                dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,bytes] {
                    page->m_consoleSession.Observe(bytes);page->m_terminalTranscript+=page->m_consoleDecoder.Feed(bytes);
                    page->terminalOutput->Text=ref new Platform::String(page->m_terminalTranscript.c_str());
                }));
            };
            auto request=[page,dispatcher](const std::string& command,bool desktop) {
                auto promise=std::make_shared<std::promise<bool>>();auto result=promise->get_future();
                dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,command,desktop,promise] {
                    bool accepted=false;page->m_functionalDispatch=true;
                    try {
                        if(desktop) {page->OnWaylandClick(nullptr,nullptr);accepted=page->m_desktopRequestAccepted;}
                        else {
                            moco::uwp::Utf8Stream decoder;auto text=decoder.Feed(command);if(!text.empty() && text.back()==L'\n')text.pop_back();
                            page->terminalCommand->Text=ref new Platform::String(text.c_str());page->terminalCommand->IsEnabled=true;
                            page->OnTerminalSend(nullptr,nullptr);accepted=page->m_consoleSendAccepted;page->terminalCommand->IsEnabled=false;
                        }
                    }catch(...) {accepted=false;}
                    page->m_functionalDispatch=false;promise->set_value(accepted);
                }));
                return result.wait_for(std::chrono::seconds(5))==std::future_status::ready && result.get();
            };
            options.consoleCommand=[request](const std::string& command){return request(command,false);};
            options.requestDesktop=[request]{return request("session\n",true);};
            options.functionalCapture=[page,local](const std::vector<std::uint32_t>& pixels) {
                const auto file=local+L"\\m9-pty-gpu.bmp";std::string detail;
                const auto hr=page->m_main->ExportRenderedFrame(file.c_str());
                const bool passed=SUCCEEDED(hr) && GpuFrameMatches(file.c_str(),pixels,&detail);
                diagnostics::Emit("functional",passed?"M9.4 PTY UTF-8 GPU readback PASS":"M9.4 PTY UTF-8 GPU readback FAIL");return passed;
            };
            options.capture=[page,local](const std::vector<std::uint32_t>& pixels) {
                std::string detail;const auto file=local+L"\\m9-gpu.bmp";
                const auto hr=page->m_main->ExportRenderedFrame(file.c_str());
                const bool passed=SUCCEEDED(hr) && GpuFrameMatches(file.c_str(),pixels,&detail);
                diagnostics::Emit("presentation","M9.1 capture HRESULT="+std::to_string(hr)+"; "+detail);
                diagnostics::Emit("presentation",passed?"M9.1 GPU readback PASS":"M9.1 GPU readback FAIL");
                TraceProcess(passed?"gpu.readback.pass":"gpu.readback.fail");return passed;
            };
            DesktopProbe(8,args.data(),options);
            if(!acceptance->State().complete) acceptance->Fail("desktop ended before the lifecycle cycle");
        } catch(Platform::Exception^ error) {acceptance->Fail("WinRT HRESULT="+std::to_string(error->HResult));}
        catch(...) {acceptance->Fail("M9 acceptance host exception");}
    }));
}
void DirectXPage::OnM41Click(Platform::Object^,RoutedEventArgs^) {RequestM41Probe();}
bool DirectXPage::TryCollectM41() {
    using namespace moco::uwp;
    const auto path=std::wstring(Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data())+L"\\m41-probe";
    std::string bytes;if(!diagnostics::ReadBounded(path+L".state",bytes))return false;
    M41Result before;if(!M41Result::Parse(bytes,before)){acceptanceStatus->Text=L"Estado M41 inválido preservado. Exporte os arquivos antes de repetir.";return true;}
    M41Result result;const auto ok=CollectM41(path,m41detail::ProcessRun(),result);
    const std::string detail=ok?"M41: GS:0="+result.tls+"; excecao="+result.exception+"; coleta_nova_abertura="+(result.collected?"sim":"nao"):"M41: falha ao coletar; arquivos anteriores preservados";
    acceptanceStatus->Text=ref new Platform::String(std::wstring(detail.begin(),detail.end()).c_str());
    if(!before.complete){sessionState->Text=L"Resultado M41 coletado; nenhuma sessão Linux iniciada.";return true;}
    return false;
}
void DirectXPage::RequestM41Probe() {
    if(!sessionButton->IsEnabled||!m_main)return;
    const auto lifecycle=m_main->GetGuestDevices().lifecycle.State();if(lifecycle.active)return;
    sessionButton->IsEnabled=false;distributionButton->IsEnabled=false;distributionSelector->IsEnabled=false;distributionMode->IsEnabled=false;
    acceptanceButton->IsEnabled=false;acceptancePersistenceButton->IsEnabled=false;m7Button->IsEnabled=false;lifecycleAcceptanceButton->IsEnabled=false;
    nativeSmokeButton->IsEnabled=false;kernelBootButton->IsEnabled=false;waylandButton->IsEnabled=false;terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;
    m_scriptedInput=true;m_acceptanceActive=true;sessionTitle->Text=L"M41 — diagnóstico nativo isolado";
    sessionState->Text=L"Sem sessão Linux ativa. O probe pode encerrar o app; reabra para coletar.";
    m_terminalTimer=ref new DispatcherTimer();m_terminalTimer->Interval=Windows::Foundation::TimeSpan{1000000};
    m_terminalTimer->Tick+=ref new Windows::Foundation::EventHandler<Platform::Object^>(this,&DirectXPage::OnTerminalTick);m_terminalTimer->Start();
    auto page=this;auto dispatcher=Dispatcher;
    Windows::System::Threading::ThreadPool::RunAsync(ref new Windows::System::Threading::WorkItemHandler([page,dispatcher](Windows::Foundation::IAsyncAction^) {
        using namespace moco::uwp;
        const std::wstring local=Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data();
        const std::wstring package=Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data();
        std::string detail;
        try {
            const auto family=Ascii(Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily);
            const auto result=RunM41(package+L"\\Assets\\LinuxElf32\\probe.elf",package+L"\\Assets\\LinuxM41\\probe.elf",local+L"\\m41-probe",family,true);
            detail="M41: GS:0="+result.tls+"; excecao="+result.exception+"; erro="+result.error+". Exporte m41-probe.json, .state, .trace e linux-runtime.jsonl.";
        }catch(...){diagnostics::Emit("m41","host exception; durable checkpoint preserved");detail="M41 interrompida; checkpoint preservado. Reabra o app para coletar.";}
        dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,detail](){page->sessionState->Text=L"Probe M41 encerrado; reabra antes de iniciar uma sessão.";page->acceptanceStatus->Text=ref new Platform::String(std::wstring(detail.begin(),detail.end()).c_str());}));
    }));
}
void DirectXPage::OnElf32Click(Platform::Object^,RoutedEventArgs^) {RequestElf32Probe();}
void DirectXPage::RequestElf32Probe() {
    if(!sessionButton->IsEnabled||!m_main)return;
    sessionButton->IsEnabled=false;distributionButton->IsEnabled=false;distributionSelector->IsEnabled=false;distributionMode->IsEnabled=false;
    acceptanceButton->IsEnabled=false;acceptancePersistenceButton->IsEnabled=false;m7Button->IsEnabled=false;lifecycleAcceptanceButton->IsEnabled=false;
    nativeSmokeButton->IsEnabled=false;kernelBootButton->IsEnabled=false;waylandButton->IsEnabled=false;
    terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;m_scriptedInput=true;m_acceptanceActive=true;
    acceptanceStatus->Text=L"Probe ELF32/TLS nativo em execução. Não inicia uma distribuição. Aguarde o relatório.";
    m_terminalTimer=ref new DispatcherTimer();m_terminalTimer->Interval=Windows::Foundation::TimeSpan{1000000};
    m_terminalTimer->Tick+=ref new Windows::Foundation::EventHandler<Platform::Object^>(this,&DirectXPage::OnTerminalTick);m_terminalTimer->Start();
    auto page=this;auto dispatcher=Dispatcher;
    Windows::System::Threading::ThreadPool::RunAsync(ref new Windows::System::Threading::WorkItemHandler([page,dispatcher](Windows::Foundation::IAsyncAction^) {
        using namespace moco::uwp;
        const std::wstring local=Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data();
        const std::wstring package=Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data();
        const auto epoch=DiagnosticUi().lifecycle.load();std::string family="unknown";Elf32ProbeResult result;bool saved=false;
        try {
            family=Ascii(Windows::System::Profile::AnalyticsInfo::VersionInfo->DeviceFamily);
            const auto report=local+L"\\elf32-probe.json";
            if(!Write(report,result.Json(family)))result.error="Cannot persist initial probe report; execution cancelled";
            else {
                diagnostics::Emit("elf32","M40 requested; bounded native fixture; Linux i386 and glibc remain disabled");
                result=RunElf32Probe(package+L"\\Assets\\LinuxElf32\\probe.elf",[&](const Elf32ProbeResult& value){saved=Write(report,value.Json(family));diagnostics::Flush();});
            }
            if(epoch!=DiagnosticUi().lifecycle.load()){result.collectionPassed=false;result.error="Lifecycle changed during probe; repeat in a fresh process";}
            const auto logs=diagnostics::Snapshot();if(!logs.callbacks||logs.errors){result.collectionPassed=false;result.error="Diagnostic callback/file delivery failed";}
            saved=Write(report,result.Json(family));diagnostics::Flush();
        }catch(...){result.complete=true;result.collectionPassed=false;result.error="M40 host exception";saved=Write(local+L"\\elf32-probe.json",result.Json(family));}
        const auto text=std::wstring(L"M40: coleta ")+(saved&&result.collectionPassed?L"concluída":L"incompleta")+L"; ELF32="+(result.arithmeticSupported?L"sim":L"não")+L"; canário GS="+(result.hostGsTlsSupported?L"sim":L"não")+L". Consulte elf32-probe.json e linux-runtime.jsonl. GS:0 Linux e exceções i386 não validados. Reinicie o app antes de outra sessão.";
        dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,text](){page->acceptanceStatus->Text=ref new Platform::String(text.c_str());}));
    }));
}
void DirectXPage::RequestM7Probe() {
    if(!sessionButton->IsEnabled || !m_main) return;
    sessionButton->IsEnabled=false;acceptanceButton->IsEnabled=false;acceptancePersistenceButton->IsEnabled=false;m7Button->IsEnabled=false;
    lifecycleAcceptanceButton->IsEnabled=false;
    nativeSmokeButton->IsEnabled=false;kernelBootButton->IsEnabled=false;waylandButton->IsEnabled=false;
    terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;m_scriptedInput=true;m_acceptanceActive=true;
    acceptanceStatus->Text=L"M7 em execução. Reinicie o app antes de outra sessão Linux.";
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
            page->acceptanceStatus->Text=passed?L"M7 passou. Consulte m7-probe.json; reinicie para validar M6.":L"M7 não passou. Consulte m7-probe.json e linux-runtime.jsonl em LocalFolder.";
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
    lifecycleAcceptanceButton->IsEnabled=false;
    waylandButton->IsEnabled=false;terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;
    m_scriptedInput=true;m_acceptanceActive=true;
    acceptanceStatus->Text=persistence?L"M6 persistência em execução; verificando os dados do disco de aceitação existente.":L"M6 inicial em execução; preparando o disco de aceitação de teste.";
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
