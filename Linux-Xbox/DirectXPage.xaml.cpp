//
// DirectXPage.xaml.cpp
// ImplementaÃ§Ã£o da classe DirectXPage.
//

#include "pch.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/optional_data_volume.h"
#include "DirectXPage.xaml.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/native_smoke.h"
#include <sstream>
#include "../MoCoLinux/src/colinux/os/uwp/kernel/kernel_boot.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/elf_exec.h"
#include "../MoCoLinux/src/colinux/os/uwp/kernel/lkl_host_api.h"
#include <ppltasks.h>
#include <fileapifromapp.h>
#include "AcceptanceDiagnostics.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/display_viewport.h"

using namespace Linux_Xbox;

using namespace Platform;
using namespace Windows::Foundation;
using namespace Windows::Foundation::Collections;
using namespace Windows::Graphics::Display;
using namespace Windows::System::Threading;
using namespace Windows::UI::Core;
using namespace Windows::UI::Input;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Xaml::Controls;
using namespace Windows::UI::Xaml::Controls::Primitives;
using namespace Windows::UI::Xaml::Data;
using namespace Windows::UI::Xaml::Input;
using namespace Windows::UI::Xaml::Media;
using namespace Windows::UI::Xaml::Navigation;
using namespace concurrency;

void DirectXPage::OnSessionClick(Object^, RoutedEventArgs^) { RequestLinuxSession(false); }
namespace {
Platform::String^ DistributionText(const std::string& value) {
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),nullptr,0);
    if(!n)return ref new Platform::String(L"");
    std::wstring text(static_cast<std::size_t>(n),L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),&text[0],n);
    return ref new Platform::String(text.c_str());
}
}
void DirectXPage::LoadDistributions() {
    using namespace moco::uwp::kernel;
    const std::wstring assets=std::wstring(Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data())+L"\\Assets";
    if(!LoadDistributionCatalog(assets+L"\\LinuxDistributions\\catalog.tsv",assets,m_distributions)) {
        distributionStatus->Text=L"Catálogo empacotado inválido ou ausente.";return;
    }
    const std::wstring local=std::wstring(Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data())+L"\\Distributions";
    std::vector<DistributionEntry> additional;
    const bool loaded=LoadDistributionCatalog(local+L"\\catalog.tsv",local,additional);
    bool conflict=false;
    if(loaded)for(const auto& item:additional) {
        bool duplicate=false;for(const auto& prior:m_distributions)if(prior.id==item.id)duplicate=true;
        if(duplicate||m_distributions.size()>=64){conflict=true;continue;}
        m_distributions.push_back(item);
    }
    if(conflict)moco::uwp::diagnostics::Emit("distribution","Local catalog: duplicate ID or entry limit; entry ignored");
    for(const auto& item:m_distributions)distributionSelector->Items->Append(DistributionText(item.name));
    distributionMode->SelectedIndex=1;distributionSelector->SelectedIndex=0;
}
void DirectXPage::OnDistributionChanged(Object^,SelectionChangedEventArgs^) {
    const int index=distributionSelector->SelectedIndex;
    if(index<0||static_cast<std::size_t>(index)>=m_distributions.size()||distributionMode->SelectedIndex<0)return;
    const auto& item=m_distributions[static_cast<std::size_t>(index)];
    const auto blocker=moco::uwp::kernel::DistributionBlocker(item,distributionMode->SelectedIndex==1);
    distributionStatus->Text=DistributionText(item.architecture+" / "+item.libc+". "+(blocker.empty()?"Pronta. Rootfs persistente por distribuicao. Desktop: sessao Wayland do app.":blocker));
    distributionButton->IsEnabled=sessionButton->IsEnabled&&blocker.empty();
}
void DirectXPage::OnDistributionClick(Object^, RoutedEventArgs^) {
    const int index=distributionSelector->SelectedIndex;
    if(!sessionButton->IsEnabled||index<0||static_cast<std::size_t>(index)>=m_distributions.size())return;
    const auto& item=m_distributions[static_cast<std::size_t>(index)];
    m_distributionConsole=distributionMode->SelectedIndex==0;
    if(!moco::uwp::kernel::DistributionBlocker(item,!m_distributionConsole).empty())return;
    m_selectedDistribution=item;m_distributionSession=true;RequestLinuxSession(false);
}
void DirectXPage::RequestLinuxPersistenceCheck() { m_terminalPersistenceCheck = true; RequestLinuxSession(true); }
void DirectXPage::RequestLinuxProgramTest(Platform::String^ name, bool preserveFiles)
{
    if (!name || name->Length() == 0 || name->Length() > 32) return;
    std::string value;
    for (unsigned i = 0; i < name->Length(); ++i) {
        const wchar_t ch = name->Data()[i];
        if (!(ch >= L'a' && ch <= L'z') && !(ch >= L'A' && ch <= L'Z') &&
            !(ch >= L'0' && ch <= L'9') && ch != L'-' && ch != L'_') return;
        value.push_back(static_cast<char>(ch));
    }
    m_terminalImportName = value;
    m_terminalPersistenceCheck = preserveFiles;
    RequestLinuxSession(true);
}
void DirectXPage::OnToggleTerminal(Object^, RoutedEventArgs^)
{
    terminalPanel->Visibility = terminalPanel->Visibility == Windows::UI::Xaml::Visibility::Visible ? Windows::UI::Xaml::Visibility::Collapsed : Windows::UI::Xaml::Visibility::Visible;
}
void DirectXPage::OnToggleControls(Object^,RoutedEventArgs^) {
    ResetGuestFocus();const bool visible=controlsPanel->Visibility==Windows::UI::Xaml::Visibility::Visible;
    controlsPanel->Visibility=visible?Windows::UI::Xaml::Visibility::Collapsed:Windows::UI::Xaml::Visibility::Visible;
    controlsToggle->Content=visible?L"Mostrar controles":L"Ocultar controles";
}
void DirectXPage::EnterInteractiveDesktop() {
    if(m_controlsHiddenForInteraction)return;
    m_controlsHiddenForInteraction=true;m_scriptedInput=false;ResetGuestFocus();
    controlsPanel->Visibility=Windows::UI::Xaml::Visibility::Collapsed;controlsToggle->Content=L"Mostrar controles";
}
void DirectXPage::RequestLinuxScriptTest(Platform::String^ script)
{
    if (!script || !script->Length() || script->Length() > 4096) return;
    std::string input;
    unsigned line = 0;
    for (unsigned i = 0; i < script->Length(); ++i) {
        const auto ch = script->Data()[i];
        if (ch != L'\n' && (ch < 32 || ch > 126)) return;
        if (ch == L'\n') line = 0; else if (++line > 254) return;
        input.push_back(static_cast<char>(ch));
    }
    m_terminalTestScript = input + '\n';
    RequestLinuxSession(true);
}
void DirectXPage::RequestQueuedLinuxTest()
{
    if(TryQueuedXboxAcceptance()) return;
    if (!sessionButton->IsEnabled || !m_main) return;
    // Device Portal launches without activation arguments. A one-shot request
    // in this app's LocalState reuses the existing isolated script driver.
    const auto folder=Windows::Storage::ApplicationData::Current->LocalFolder->Path;
    const std::wstring path=std::wstring(folder->Data())+L"\\linux-portal-test.txt";
    const auto file=CreateFileFromAppW(path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file==INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER length{}; DWORD count=0; char bytes[8193]{};
    const bool valid=GetFileSizeEx(file,&length) && length.QuadPart>0 && length.QuadPart<=8192 &&
        ReadFile(file,bytes,static_cast<DWORD>(length.QuadPart),&count,nullptr) && count==length.QuadPart;
    CloseHandle(file);
    if (!DeleteFileFromAppW(path.c_str())) return; // Never replay an unconsumed request.
    const std::string header="MOCO_LINUX_TEST_V1\n";
    const std::string request(bytes,count);
    if (!valid || request.compare(0,header.size(),header)!=0 || request.size()<=header.size() || request.size()-header.size()>4096) return;
    std::wstring script;
    for (std::size_t i=header.size();i<request.size();++i) {
        const auto ch=static_cast<unsigned char>(request[i]);
        if (ch!='\n' && (ch<32 || ch>126)) return;
        script.push_back(ch);
    }
    const auto end=script.find(L'\n');
    const auto first=script.substr(0,end);
    if (first.size()>11 && first.compare(0,5,L"echo ")==0 && first.compare(first.size()-6,6,L"-begin")==0) {
        const auto id=first.substr(5,first.size()-11);
        bool validId=!id.empty() && id.size()<=80;
        for (auto ch:id) if (!(ch>=L'a' && ch<=L'z') && !(ch>=L'A' && ch<=L'Z') && !(ch>=L'0' && ch<=L'9') && ch!=L'-') validId=false;
        if (validId) m_portalRequestId=id;
    }
    RequestLinuxScriptTest(ref new Platform::String(script.c_str()));
}
void DirectXPage::OnUsbScanClick(Object^,RoutedEventArgs^)
{
    usbScanButton->IsEnabled=false;usbStatus->Text=L"Consultando dispositivos USB acess\u00edveis...";
    auto page=this;auto dispatcher=Dispatcher;
    ThreadPool::RunAsync(ref new WorkItemHandler([page,dispatcher](IAsyncAction^) {
        std::wstring message;try {
            auto storage=moco::uwp::CreateRemovableStorage();auto error=storage->Initialize();std::vector<moco::uwp::ExternalItem> roots;
            if(!error)error=storage->List(1,roots);storage->Finish();
            if(error)message=L"USB indispon\u00edvel ou sem permiss\u00e3o. Consulte linux-runtime.jsonl.";
            else if(roots.empty())message=L"Nenhum dispositivo USB acess\u00edvel foi encontrado. Conecte a m\u00eddia e atualize.";
            else message=L"USB: "+std::to_wstring(roots.size())+L" dispositivo(s). No Linux: ls /mnt/usb (leitura e escrita).";
            moco::uwp::diagnostics::Emit("usb","discovery; roots="+std::to_string(roots.size())+"; status="+std::to_string(error));
        }catch(...) {message=L"Falha ao consultar USB. Consulte linux-runtime.jsonl.";}
        dispatcher->RunAsync(CoreDispatcherPriority::Normal,ref new DispatchedHandler([page,message] {page->usbStatus->Text=ref new Platform::String(message.c_str());page->usbScanButton->IsEnabled=true;}));
    }));
}

void DirectXPage::OnTerminalSend(Object^, RoutedEventArgs^)
{
    m_consoleSendAccepted=false;
    if (!terminalCommand->IsEnabled || !m_main) return;
    const std::wstring text(terminalCommand->Text->Data());
    // UTF-8 console input; command editing remains in the XAML text control.
    const int count = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string input(static_cast<std::size_t>(count), '\0');
    if (count) WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &input[0], count, nullptr, nullptr);
    input += '\n';
    if(!m_distributionConsole && (input=="session\n" || input=="desktop\n" || input=="wayland\n"))m_main->GetGuestDevices().ResetInput();
    if (input.size() > 255) { terminalOutput->Text += L"\nComando excede 254 bytes UTF-8."; return; }
    if (m_distributionConsole?m_main->GetGuestDevices().FeedConsole(input):moco::uwp::SubmitConsole(m_main->GetGuestDevices(),m_consoleSession,input)) {
        m_consoleSendAccepted=true;terminalCommand->Text = L"";
        if(m_consoleSession.requested) {terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;waylandButton->IsEnabled=false;}
    } else {
        m_terminalTranscript+=L"\nComando nÃ£o enviado: sessÃ£o suspensa, entrada encerrada ou fila cheia.\n";
        terminalOutput->Text=ref new Platform::String(m_terminalTranscript.c_str());
    }
}
void DirectXPage::OnTerminalKeyDown(Object^ sender, Windows::UI::Xaml::Input::KeyRoutedEventArgs^ e)
{
    if (e->Key == Windows::System::VirtualKey::Enter) { e->Handled = true; OnTerminalSend(sender, nullptr); }
}
void DirectXPage::DrainTerminal()
{
    const auto output = m_main->GetGuestDevices().TakeConsoleOutput();
    if (output.empty()) return;
    m_consoleSession.Observe(output);
    if(!m_terminalValidation) {
        if(m_consoleSession.ready && !m_consoleSession.desktop)m_controlsHiddenForInteraction=false;
        waylandButton->IsEnabled=!m_distributionConsole && m_consoleSession.CanOpenDesktop();
        waylandButton->Content=m_consoleSession.desktop?"Desktop aberto":"Abrir desktop";
        terminalCommand->IsEnabled=m_distributionConsole || (!m_consoleSession.desktop && !m_consoleSession.requested);terminalSend->IsEnabled=terminalCommand->IsEnabled;
        if(!m_distributionConsole && m_consoleSession.desktop) {
            terminalPanel->Visibility=Windows::UI::Xaml::Visibility::Collapsed;EnterInteractiveDesktop();
        }
        if(m_consoleSession.desktop)sessionState->Text=L"Desktop Linux ativo";
        else if(m_distributionConsole)sessionState->Text=L"Console da distribuição ativo";
        else if(m_consoleSession.ready)sessionState->Text=L"Console Linux pronto; preparando a sessão gráfica";
        if(m_consoleSession.desktop) acceptanceStatus->Text=L"Desktop ativo. Use o Terminal dentro do desktop; ao sair da sessÃ£o, este console volta a aceitar comandos.";
    }
    const auto text=m_consoleDecoder.Feed(output);
    m_terminalTranscript += text;
    if (m_terminalTranscript.size() > 65536) m_terminalTranscript.erase(0, m_terminalTranscript.size() - 65536);
    terminalOutput->Text = ref new Platform::String(m_terminalTranscript.c_str());
    terminalScroll->ChangeView(nullptr, terminalScroll->ScrollableHeight, nullptr);
}
void DirectXPage::OnTerminalTick(Object^, Object^)
{
    if(m_acceptanceActive) {
        if(m_lifecycleAcceptance) {
            const auto state=m_lifecycleAcceptance->State();
            const auto& trace=moco::uwp::SharedProcessDiagnostics();
            dashboardDepartureButton->IsEnabled=state.phase=="armed" && trace && !trace->State().current.departure;
            cancelDashboardButton->IsEnabled=state.functional && state.phase=="armed" && !state.complete;
            if(state.cancelled) {m_scriptedInput=false;if(!m_dashboardCollectionShown)acceptanceStatus->Text=L"Espera cancelada sem aprovaÃ§Ã£o da M9. Desktop liberado; use mouse e Terminal dentro das janelas.";}
            if(state.passed)EnterInteractiveDesktop();
            if(!m_dashboardCollectionShown && !state.cancelled) {
            if(state.functional && state.phase=="preparing") acceptanceStatus->Text=state.functionalStage=="console"?L"Etapa 1/4: verificando comando e resposta UTF-8 no console...":state.functionalStage=="open-desktop"?L"Etapa 2/4: acionando Abrir desktop...":state.functionalStage=="pty-utf8"?L"Etapa 3/4: verificando UTF-8 no Terminal BusyBox...":L"Etapa 4/4: verificando mouse, foco e liberaÃ§Ã£o de teclas...";
            else if(state.phase=="armed") acceptanceStatus->Text=trace && trace->State().current.departure?L"Ida registrada. Abra o dashboard; ao voltar, confirme o retorno e colete os arquivos.":L"M9.4 funcional pronta. Prepare a ida ao dashboard ou cancele a espera para usar o desktop.";
            else if(state.phase=="paused" && m_windowVisible) acceptanceStatus->Text=L"M9.2: checkpoint concluÃ­do; aguardando o hook de retomada. Se permanecer assim apÃ³s voltar, exporte m9-continuity.json, m9-acceptance.json e linux-runtime.jsonl.";
            else if(state.passed) {acceptanceStatus->Text=L"M9.1 passou: processos/TLS, GPU e entrada preservados. Desktop continua ativo. RelatÃ³rio: m9-acceptance.json.";m_scriptedInput=false;}
            else if(state.complete) acceptanceStatus->Text=L"M9.1 nÃ£o passou. Consulte m9-acceptance.json e linux-runtime.jsonl. Reinicie o app antes de repetir.";
            }
        }
        if(++m_terminalTestTicks%10==0) moco::uwp::diagnostics::Emit("resources","sample usage="+std::to_string(Windows::System::MemoryManager::AppMemoryUsage)+"; limit="+std::to_string(Windows::System::MemoryManager::AppMemoryUsageLimit));
        const auto record=TakeDiagnosticUi();
        if(!record.empty()) {
            const int count=MultiByteToWideChar(CP_UTF8,0,record.data(),static_cast<int>(record.size()),nullptr,0);
            std::wstring text(static_cast<std::size_t>(count),L'\0');
            if(count) MultiByteToWideChar(CP_UTF8,0,record.data(),static_cast<int>(record.size()),&text[0],count);
            m_terminalTranscript+=text;
            if(m_terminalTranscript.size()>32768) m_terminalTranscript.erase(0,m_terminalTranscript.size()-32768);
            terminalOutput->Text=ref new Platform::String(m_terminalTranscript.c_str());
        }
        return;
    }
    DrainTerminal();
    if (m_terminalValidation && !m_terminalTestScript.empty()) {
        ++m_terminalTestTicks;
        if (m_terminalTestTicks >= 10 && (m_terminalTestTicks - 10) % 5 == 0) {
            const auto end = m_terminalTestScript.find('\n');
            m_main->GetGuestDevices().FeedConsole(m_terminalTestScript.substr(0, end + 1));
            m_terminalTestScript.erase(0, end + 1);
            if (m_terminalTestScript.empty()) m_main->GetGuestDevices().CloseConsoleInput();
        }
        return;
    }
    if (m_terminalValidation && ++m_terminalTestTicks == 10) {
        terminalCommand->Text = L"echo terminal-input-a\u00e7\u00e3o";
        OnTerminalSend(nullptr, nullptr);
        m_main->GetGuestDevices().FeedConsole("exec /bin/missing\n");
        if (m_terminalImportName.empty()) {
            if (!m_terminalPersistenceCheck)
                m_main->GetGuestDevices().FeedConsole("cp /bin/moco-argv /home/moco-argv\ncp /bin/moco-argv.moco /home/moco-argv.moco\nexec /home/moco-argv hello Linux\nchmod 755 /home/moco-argv\n");
            m_main->GetGuestDevices().FeedConsole("exec /home/moco-argv hello Linux\n");
        } else m_main->GetGuestDevices().FeedConsole("exec /home/apps/" + m_terminalImportName + "/program hello Linux\n");
        if (!m_terminalPersistenceCheck)
            m_main->GetGuestDevices().FeedConsole("write /home/native-validation-note.txt appcontainer-persistent-ok\n");
        m_main->GetGuestDevices().FeedConsole("cat /home/native-validation-note.txt\ncat /home/desktop-note.txt\nuname\npwd\nmkdir /work\ncd /work\nwrite note terminal-vfs-ok\ncat note\nls\ngraphics\ndesktop\ncat /home/desktop-note.txt\nexit\n");
    }
    if (m_terminalValidation && !m_terminalTestClicks && m_terminalTranscript.find(L"desktop: ready\n") != std::wstring::npos) {
        m_terminalTestClicks = true;
        auto& devices = m_main->GetGuestDevices();
        devices.PushInput({moco::uwp::HostInput::Kind::PointerButton, 1, 880, 140, true});
        devices.PushInput({moco::uwp::HostInput::Kind::PointerButton, 2, 880, 140, false});
        devices.PushInput({moco::uwp::HostInput::Kind::PointerButton, 1, 1060, 140, true});
        devices.PushInput({moco::uwp::HostInput::Kind::PointerButton, 2, 1060, 140, false});
    }
}
void DirectXPage::RequestLinuxSession(bool validation)
{
    if (!sessionButton->IsEnabled || !m_main) return;
    sessionButton->IsEnabled = false;
    distributionButton->IsEnabled = false;
    distributionSelector->IsEnabled=false;distributionMode->IsEnabled=false;
    lifecycleAcceptanceButton->IsEnabled=false;
    acceptancePersistenceButton->IsEnabled = false;
    nativeSmokeButton->IsEnabled = false;
    kernelBootButton->IsEnabled = false;
    diagnosticPanel->Visibility = Windows::UI::Xaml::Visibility::Collapsed;
    if(!validation) {acceptanceButton->Visibility=Windows::UI::Xaml::Visibility::Collapsed;acceptancePersistenceButton->Visibility=Windows::UI::Xaml::Visibility::Collapsed;lifecycleAcceptanceButton->Visibility=Windows::UI::Xaml::Visibility::Collapsed;dashboardControls->Visibility=Windows::UI::Xaml::Visibility::Collapsed;}
    terminalCommand->IsEnabled = true; terminalSend->IsEnabled = true; waylandButton->IsEnabled = false;
    if(!validation){
        sessionTitle->Text=m_distributionSession?DistributionText(m_selectedDistribution.name):L"Ambiente Linux LKL";
        sessionState->Text=L"Inicializando kernel e ambiente Linux...";
        controlsPanel->Visibility=Windows::UI::Xaml::Visibility::Collapsed;controlsToggle->Content=L"Mostrar controles";
        terminalPanel->Visibility=m_distributionConsole?Windows::UI::Xaml::Visibility::Visible:Windows::UI::Xaml::Visibility::Collapsed;
    }
    m_terminalValidation = validation;
    m_scriptedInput = validation;
    if (validation) {
        moco::uwp::HostInput discarded;
        while (m_main->GetGuestDevices().PopInput(discarded)) {}
    }
    m_terminalTranscript = L"Inicializando kernel Linux...\n";
    terminalOutput->Text = ref new Platform::String(m_terminalTranscript.c_str());
    m_terminalTimer = ref new DispatcherTimer();
    m_terminalTimer->Interval = Windows::Foundation::TimeSpan{1000000};
    m_terminalTimer->Tick += ref new EventHandler<Object^>(this, &DirectXPage::OnTerminalTick);
    m_terminalTimer->Start();
    if (!validation) m_main->GetGuestDevices().FeedConsole(m_distributionSession?(m_distributionConsole?"cat /etc/os-release\nuname\n":"session\n"):"session\n");
    auto page = this;
    auto dispatcher = Dispatcher;
    ThreadPool::RunAsync(ref new WorkItemHandler([page, dispatcher](IAsyncAction^)
    {
        std::wostringstream report;
        if (!page->m_portalRequestId.empty()) report << L"PORTAL REQUEST " << page->m_portalRequestId << L"\n";
#if defined(_M_X64)
        const std::wstring local = Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data();
        if (!page->m_portalRequestId.empty()) {
            std::string id;
            for (auto ch:page->m_portalRequestId) id.push_back(static_cast<char>(ch)); // ID was validated as ASCII.
            const auto features=IsProcessorFeaturePresent(PF_RDWRFSGSBASE_AVAILABLE)!=FALSE;
            const auto live="PORTAL REQUEST "+id+"\nHOST pid="+std::to_string(GetCurrentProcessId())+
                "; fsgsbase="+(features ? "1" : "0")+"; stage=before-kernel\n";
            const auto file=CreateFileFromAppW((local+L"\\linux-portal-live.log").c_str(),GENERIC_WRITE,FILE_SHARE_READ,
                nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
            if (file!=INVALID_HANDLE_VALUE) {
                DWORD written=0; WriteFile(file,live.data(),static_cast<DWORD>(live.size()),&written,nullptr);
                FlushFileBuffers(file); CloseHandle(file);
            }
        }
        std::wstring image = local + (page->m_terminalValidation ? L"\\linux-home-validation.img" : L"\\linux-home.img");
        if(page->m_distributionSession && page->m_selectedDistribution.homePolicy=="private") {
            const auto& id=page->m_selectedDistribution.id;
            image=local+L"\\linux-home-"+std::wstring(id.begin(),id.end())+L".img";
        }
        const std::wstring homeImage=image;
        const std::wstring seed = std::wstring(Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data()) + L"\\Assets\\LinuxHomeSeed.img";
        const bool copied = CopyFileFromAppW(seed.c_str(), image.c_str(), TRUE) != FALSE;
        const DWORD copyError = copied ? ERROR_SUCCESS : GetLastError();
        moco::uwp::kernel::KernelBootResult result;
        moco::uwp::kernel::SetKernelLogFile((local + L"\\linux-kernel-session.log").c_str());
        if (copied || copyError == ERROR_FILE_EXISTS || copyError == ERROR_ALREADY_EXISTS) {
            moco::uwp::kernel::RootfsOptions distribution;
            moco::uwp::kernel::DataVolume distributionHome;
            std::int64_t rootfsReady=0;
            if(page->m_distributionSession){
                const auto& selected=page->m_selectedDistribution;
                image=local+L"\\linux-rootfs-"+std::wstring(selected.id.begin(),selected.id.end())+L".img";
                const auto rootSeed=moco::uwp::kernel::DistributionImagePath(selected);
                if(!moco::uwp::kernel::VerifyDistributionImage(selected))rootfsReady=-74;
                else if(!CopyFileFromAppW(rootSeed.c_str(),image.c_str(),TRUE)){const auto e=GetLastError();if(e!=ERROR_FILE_EXISTS&&e!=ERROR_ALREADY_EXISTS)rootfsReady=-5;}
                distribution.console=page->m_distributionConsole;distribution.shell=selected.shell;
                distributionHome.path=homeImage;distributionHome.filesystem="minix";distributionHome.readOnly=false;
                report<<L"Distribuicao: "+std::wstring(selected.id.begin(),selected.id.end())+L"; rootfs persistente; /home preservado.\n";
                moco::uwp::diagnostics::Emit("distribution","id="+selected.id+"; mode="+(distribution.console?"console":"app-wayland")+"; prepare="+std::to_string(rootfsReady));
            }
            const std::wstring userspace = std::wstring(Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data()) + L"\\Assets\\LinuxUserspace\\busybox.elf";
            moco::uwp::kernel::ExecImage bundled;
            const auto loaded = moco::uwp::kernel::LoadHostExecPackage(userspace.c_str(), (userspace + L".moco").c_str(), bundled);
            const std::wstring loader=std::wstring(Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data())+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1";
            moco::uwp::kernel::ExecImage interpreter;
            const auto loaderStatus=loaded?loaded:moco::uwp::kernel::LoadHostExecPackage(loader.c_str(),(loader+L".moco").c_str(),interpreter);
            moco::uwp::kernel::GraphicsBundle graphics;
            const std::wstring graphicsPath=std::wstring(Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data())+L"\\Assets\\LinuxGraphics";
            const auto graphicsStatus=loaderStatus?loaderStatus:moco::uwp::kernel::LoadHostGraphicsBundle(graphicsPath.c_str(),graphics);
            if(!page->m_terminalValidation)page->m_main->GetGuestDevices().SetExternalStorage(moco::uwp::CreateRemovableStorage());
            moco::uwp::kernel::DataVolume data;
            const bool hasData=!page->m_terminalValidation && !page->m_distributionSession && moco::uwp::kernel::OptionalDataVolume(local,data);
            if(rootfsReady){result.status=result.rootfsStatus=rootfsReady;report<<L"Falha ao preparar a imagem rootfs; nenhum disco foi recriado.\n";}
            else if (!loaded && !loaderStatus && !graphicsStatus) result = moco::uwp::kernel::RunLinuxSession(page->m_main->GetGuestDevices(), image.c_str(), nullptr, nullptr, &bundled,&interpreter,&graphics,page->m_distributionSession?&distributionHome:hasData?&data:nullptr,page->m_distributionSession?&distribution:nullptr);
            else if(!loaded && !loaderStatus) { result.status=graphicsStatus; result.terminalStatus=graphicsStatus; report << L"Falha ao validar Wayland: " << graphicsStatus << L"\n"; }
            else if(!loaded) { result.status=loaderStatus; result.terminalStatus=loaderStatus; report << L"Falha ao validar o loader musl: " << loaderStatus << L"\n"; }
            else { result.status = loaded; result.terminalStatus = loaded; report << L"Falha ao validar o userspace Linux empacotado: " << loaded << L"\n"; }
        }
        else { result.status = -5; result.mount = -5; }
        moco::uwp::kernel::SetKernelLogFile(nullptr);
        if (result.status && result.mount) report << L"Preparacao do disco: Win32=" << copyError << L"; mount=" << result.mount << L"\n";
        std::uint64_t generation = 0;
        std::vector<std::uint32_t> pixels;
        page->m_main->GetGuestDevices().Snapshot(generation, pixels);
        const bool validImage = pixels.size() == 1280 * 720 && pixels[0] == 0xff101c30u &&
            pixels[100 * 1280 + 140] == 0xff223954u;
        HRESULT render = E_PENDING;
        if (page->m_terminalValidation) {
            const std::wstring path = std::wstring(Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data()) + L"\\linux-framebuffer.bmp";
            render = page->m_main->ExportRenderedFrame(path.c_str());
        }
        report << L"\nSESSION status=" << result.status << L"; terminal=" << result.terminalStatus
               << L"; rootfs=" << result.rootfsStatus << L"; rootfs_unmount=" << result.rootfsUnmount
               << L"; exit=" << result.terminalExit << L"; syscalls=" << result.terminalSyscalls
               << L"; data_mount=" << result.dataMount << L"; data_readonly=" << result.dataReadOnly
               << L"; framebuffer=" << validImage << L"; halt=" << result.halt << L"; render=" << render
               << L"; mount=" << result.mount << L"; unmount=" << result.unmount << L"; flush=" << result.diskFlush
               << L"; sync=" << result.diskSync << L"; exec=" << result.execTransitions
               << L"; fault=0x" << std::hex << result.terminalFaultCode << L"; rip=0x" << result.terminalFaultInstruction
               << L"; address=0x" << result.terminalFaultAddress << L"; fs_expected=0x" << result.terminalFaultExpectedFs
               << L"; fs_observed=0x" << result.terminalFaultObservedFs << std::dec << L"; signal=" << result.terminalSignal
               << L"; resumes=" << result.terminalResumes << L"; yields=" << result.terminalYields
               << L"; fs_repairs=" << result.terminalTlsRecoveries << L"\n";
#else
        report << L"A sessao Linux requer x64.\n";
#endif
        auto summary = ref new Platform::String(report.str().c_str());
        dispatcher->RunAsync(CoreDispatcherPriority::Normal, ref new DispatchedHandler([page, summary]()
        {
            page->m_terminalTimer->Stop();
            page->DrainTerminal();
            page->sessionState->Text=L"Sessão encerrada. Reabra o app para iniciar outro ambiente.";
            page->terminalPanel->Visibility=Windows::UI::Xaml::Visibility::Visible;
            page->terminalCommand->IsEnabled = false; page->terminalSend->IsEnabled = false; page->waylandButton->IsEnabled = false;
            page->m_terminalTranscript += summary->Data();
            page->m_terminalTranscript += L"Sessao encerrada. Reinicie o app para iniciar novamente.\nSESSION COMPLETE\n";
            auto transcript = ref new Platform::String(page->m_terminalTranscript.c_str());
            page->terminalOutput->Text = transcript;
            create_task(Windows::Storage::ApplicationData::Current->LocalFolder->CreateFileAsync(
                "linux-session.log", Windows::Storage::CreationCollisionOption::ReplaceExisting)).then(
                [transcript](Windows::Storage::StorageFile^ file) { return Windows::Storage::FileIO::WriteTextAsync(file, transcript); }).then(
                [](task<void> done) { try { done.get(); } catch (...) {} });
        }));
    }));
}

void DirectXPage::RequestKernelBoot() { OnKernelBootClick(nullptr, nullptr); }
void DirectXPage::OnKernelBootClick(Object^ sender, RoutedEventArgs^ e)
{
    if (!kernelBootButton->IsEnabled) return;
    sessionButton->IsEnabled = false;
    acceptancePersistenceButton->IsEnabled = false;
    kernelBootButton->IsEnabled = false;
    kernelBootStatus->Text = L"Iniciando kernel Linux...";
    auto weak = Platform::WeakReference(this);
    auto dispatcher = Dispatcher;
    ThreadPool::RunAsync(ref new WorkItemHandler([weak, dispatcher](IAsyncAction^)
    {
        auto page = weak.Resolve<DirectXPage>();
        if (!page) return;
        std::wostringstream report;
#if defined(_M_X64)
        try {
            const std::wstring livePath = std::wstring(Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data()) + L"\\kernel-live.log";
            moco::uwp::kernel::SetKernelLogFile(livePath.c_str());
            const auto result = moco::uwp::kernel::RunKernelBootProbe();
            moco::uwp::kernel::SetKernelLogFile(nullptr);
            report << (result.status == 0 ? L"Kernel Linux iniciado e verificado.\n" : L"Falha no teste do kernel.\n");
            report << L"status=" << result.status << L"; boot=" << result.boot << L"; running=" << result.running
                   << L"; uname=" << result.uname << L"; write=" << result.written << L"; read=" << result.read
                   << L"; halt=" << result.halt << L"\n";
            report << L"ELF status=" << result.elfStatus << L"; exit=" << result.elfExit
                   << L"; syscalls=" << result.elfSyscalls << L"; kernel_calls=" << result.kernelCalls
                   << L"; fork_state=" << result.forkState << L"\n";
            for (unsigned char ch : result.elfOutput) report << wchar_t(ch);
            for (unsigned char ch : result.release) report << wchar_t(ch);
            report << L"\n";
            for (unsigned char ch : result.log) report << wchar_t(ch);
            report << L"\nTeste concluido. Reinicie o app para repetir. Desktop Linux ainda indisponivel.";
        } catch (...) { report << L"Falha ao preparar o kernel Linux."; }
#else
        report << L"O kernel experimental requer a compilacao x64.";
#endif
        auto message = ref new Platform::String(report.str().c_str());
        concurrency::create_task(Windows::Storage::ApplicationData::Current->LocalFolder->CreateFileAsync(
            "kernel-boot.log", Windows::Storage::CreationCollisionOption::ReplaceExisting)).then(
            [message](Windows::Storage::StorageFile^ file)
            { return Windows::Storage::FileIO::WriteTextAsync(file, message); }).then(
            [](concurrency::task<void> completion) { try { completion.get(); } catch (...) {} });
        dispatcher->RunAsync(CoreDispatcherPriority::Normal, ref new DispatchedHandler([page, message]()
        { page->kernelBootStatus->Text = message; }));
    }));
}

void DirectXPage::RequestNativeSmoke()
{
    OnNativeSmokeClick(nullptr, nullptr);
}

void DirectXPage::OnNativeSmokeClick(Object^ sender, RoutedEventArgs^ e)
{
    if (!nativeSmokeButton->IsEnabled || !m_main) return;
    nativeSmokeButton->IsEnabled = false;
    nativeSmokeStatus->Text = L"Executando ELF de teste...";
    auto weak = Platform::WeakReference(this);
    auto dispatcher = Dispatcher;
    ThreadPool::RunAsync(ref new WorkItemHandler([weak, dispatcher](IAsyncAction^)
    {
        auto page = weak.Resolve<DirectXPage>();
        if (!page) return;
        std::wostringstream report;
        try {
            critical_section::scoped_lock lock(page->m_main->GetCriticalSection());
            auto& devices = page->m_main->GetGuestDevices();
            const bool banks = moco::uwp::RunNativeMemoryBankProbe();
            report << (banks ? L"Native memory banks: PASS\n" : L"Native memory banks: FAIL\n");
            const bool images = moco::uwp::RunNativeImageBankProbe();
            report << (images ? L"Native image banks: PASS\n" : L"Native image banks: FAIL\n");
            const auto result = moco::uwp::RunNativeSmoke(devices);
            const auto output = devices.TakeConsoleOutput();
            report << (result.status == 0 && result.exitCode == 37 ? L"ELF executado.\n" : L"Falha no teste ELF.\n");
            report << L"status=" << result.status << L"; exit=" << result.exitCode
                   << L"; syscalls=" << result.syscallCount << L"; host=" << result.hostError
                   << L"; fault=" << result.faultCode << L"\n";
            for (unsigned char ch : output) report << wchar_t(ch);
            report << L"\nEste teste nao inicializa o kernel Linux.";
        } catch (...) { report << L"Falha ao preparar a execucao nativa."; }
        auto message = ref new Platform::String(report.str().c_str());
        // Persist diagnostic evidence inside this app's LocalFolder.
        concurrency::create_task(Windows::Storage::ApplicationData::Current->LocalFolder->CreateFileAsync(
            "native-smoke.log", Windows::Storage::CreationCollisionOption::ReplaceExisting)).then(
            [message](Windows::Storage::StorageFile^ file)
            { return Windows::Storage::FileIO::WriteTextAsync(file, message); }).then(
            [](concurrency::task<void> completion) { try { completion.get(); } catch (...) {} });
        // Persist the actual AppContainer outcome for host/device diagnostics.
        create_task(Windows::Storage::ApplicationData::Current->LocalFolder->CreateFileAsync(
            "native-smoke.log", Windows::Storage::CreationCollisionOption::ReplaceExisting))
            .then([message](Windows::Storage::StorageFile^ file) {
                return Windows::Storage::FileIO::WriteTextAsync(file, message);
            }).then([](task<void> completion) {
                try { completion.get(); } catch (...) { /* UI still reports the outcome. */ }
            });
        dispatcher->RunAsync(CoreDispatcherPriority::Normal, ref new DispatchedHandler([page, message]()
        {
            page->nativeSmokeStatus->Text = message;
            page->nativeSmokeButton->IsEnabled = true;
        }));
    }));
}

DirectXPage::DirectXPage():
	m_windowVisible(true),
	m_coreInput(nullptr)
{
	InitializeComponent();
    if(const auto& trace=moco::uwp::SharedProcessDiagnostics()) {
        const auto state=trace->State();
        if(state.previousOutcome=="process-restarted-before-resume" || state.previousOutcome=="process-restarted-during-resume")
            acceptanceStatus->Text=L"M9.2: nova execuÃ§Ã£o apÃ³s checkpoint pendente. A sessÃ£o anterior nÃ£o foi confirmada neste processo. Consulte m9-continuity.json e os arquivos preservados antes de iniciar outro teste.";
        if(state.previous.departure) acceptanceStatus->Text=L"M9.3: nova abertura apÃ³s uma ida ao dashboard registrada. Confirme o retorno e colete os arquivos antes de iniciar outro teste.";
    }

	// Registre manipuladores de eventos para o ciclo de vida da pÃ¡gina.
	CoreWindow^ window = Window::Current->CoreWindow;

	window->VisibilityChanged +=
		ref new TypedEventHandler<CoreWindow^, VisibilityChangedEventArgs^>(this, &DirectXPage::OnVisibilityChanged);

	window->KeyDown += ref new TypedEventHandler<CoreWindow^, KeyEventArgs^>(this, &DirectXPage::OnGuestKeyDown);
	window->Activated += ref new TypedEventHandler<CoreWindow^, WindowActivatedEventArgs^>(this, &DirectXPage::OnGuestActivated);
    window->KeyUp += ref new TypedEventHandler<CoreWindow^, KeyEventArgs^>(this, &DirectXPage::OnGuestKeyUp);

    DisplayInformation^ currentDisplayInformation = DisplayInformation::GetForCurrentView();

	currentDisplayInformation->DpiChanged +=
		ref new TypedEventHandler<DisplayInformation^, Object^>(this, &DirectXPage::OnDpiChanged);

	currentDisplayInformation->OrientationChanged +=
		ref new TypedEventHandler<DisplayInformation^, Object^>(this, &DirectXPage::OnOrientationChanged);

	DisplayInformation::DisplayContentsInvalidated +=
		ref new TypedEventHandler<DisplayInformation^, Object^>(this, &DirectXPage::OnDisplayContentsInvalidated);

	swapChainPanel->CompositionScaleChanged += 
		ref new TypedEventHandler<SwapChainPanel^, Object^>(this, &DirectXPage::OnCompositionScaleChanged);

	swapChainPanel->SizeChanged +=
		ref new SizeChangedEventHandler(this, &DirectXPage::OnSwapChainPanelSizeChanged);

	// Neste ponto, temos acesso ao dispositivo. 
	// Ã‰ possÃ­vel criar recursos dependentes do dispositivo.
	m_deviceResources = std::make_shared<DX::DeviceResources>();
	m_deviceResources->SetSwapChainPanel(swapChainPanel);

	m_main = std::unique_ptr<Linux_XboxMain>(new Linux_XboxMain(m_deviceResources));
	// Registre nosso SwapChainPanel para obter eventos de ponteiro de entrada independentes
	auto workItemHandler = ref new WorkItemHandler([this] (IAsyncAction ^)
	{
		// A CoreIndependentInputSource gerarÃ¡ eventos de ponteiro para os tipos de dispositivo especificados em qualquer thread em que Ã© criada.
		m_coreInput = swapChainPanel->CreateCoreIndependentInputSource(
			Windows::UI::Core::CoreInputDeviceTypes::Mouse |
			Windows::UI::Core::CoreInputDeviceTypes::Touch |
			Windows::UI::Core::CoreInputDeviceTypes::Pen
			);
        m_coreInput->PointerCursor=ref new CoreCursor(CoreCursorType::Arrow,0);

		// Registre-se para eventos de ponteiros, os quais serÃ£o gerados no thread em segundo plano.
		m_coreInput->PointerPressed += ref new TypedEventHandler<Object^, PointerEventArgs^>(this, &DirectXPage::OnPointerPressed);
		m_coreInput->PointerMoved += ref new TypedEventHandler<Object^, PointerEventArgs^>(this, &DirectXPage::OnPointerMoved);
		m_coreInput->PointerReleased += ref new TypedEventHandler<Object^, PointerEventArgs^>(this, &DirectXPage::OnPointerReleased);
		m_coreInput->PointerWheelChanged += ref new TypedEventHandler<Object^, PointerEventArgs^>(this, &DirectXPage::OnPointerWheel);

		// Comece a processar as mensagens de entrada conforme forem entregues.
		m_coreInput->Dispatcher->ProcessEvents(CoreProcessEventsOption::ProcessUntilQuit);
	});

	// Execute a tarefa em um thread de segundo plano dedicado de alta prioridade.
	m_inputLoopWorker = ThreadPool::RunAsync(workItemHandler, WorkItemPriority::High, WorkItemOptions::TimeSliced);

	m_main->StartRenderLoop();
    LoadDistributions();
}

DirectXPage::~DirectXPage()
{
	// Interrompa a renderizaÃ§Ã£o e o processamento de eventos em destruiÃ§Ã£o.
	m_main->StopRenderLoop();
	if (m_coreInput != nullptr) m_coreInput->Dispatcher->StopProcessEvents();
}

// Salva o estado atual do aplicativo para eventos de suspensÃ£o e de encerramento.
unsigned long long DirectXPage::SaveInternalState(IPropertySet^ state)
{
    if(!m_main) return 0;
    m_lifecycleSuspended=true;
    moco::uwp::TraceProcess("suspend.page.enter");
    const auto generation=m_main->GetGuestDevices().SuspendSession();
    try {
    if(m_lifecycleAcceptance) m_lifecycleAcceptance->Suspending(generation,m_main->GetGuestDevices().lifecycle.State());
    moco::uwp::TraceProcess("suspend.render.stop.begin");m_main->StopRenderLoop();
    moco::uwp::TraceProcess("suspend.render.stop.exit");
    {moco::uwp::TraceProcess("suspend.render.lock.wait");critical_section::scoped_lock lock(m_main->GetCriticalSection());moco::uwp::TraceProcess("suspend.trim.begin");m_deviceResources->Trim();moco::uwp::TraceProcess("suspend.trim.exit");}
    state->Insert("M9Pending",Windows::Foundation::PropertyValue::CreateBoolean(true));
    moco::uwp::diagnostics::Emit("lifecycle","M9 suspend requested generation="+std::to_string(generation));
    return generation;
    } catch(...) {CancelSuspend(generation);throw;}
}
void DirectXPage::CancelSuspend(unsigned long long generation)
{
    if(m_main && generation) m_main->GetGuestDevices().CancelSuspendSession(generation);
    if(m_lifecycleAcceptance) m_lifecycleAcceptance->Fail("suspend cancelled or exception");
}
void DirectXPage::CompleteSuspend(unsigned long long generation,unsigned timeoutMs)
{
    if(!m_main) return;
    auto& lifecycle=m_main->GetGuestDevices().lifecycle;
    const bool complete=lifecycle.Wait(generation,timeoutMs);const auto state=lifecycle.State();
    const bool paused=complete && state.active && state.phase==moco::uwp::SessionLifecycle::Phase::Paused;
    if(const auto& trace=moco::uwp::SharedProcessDiagnostics()) trace->Checkpoint(state);
    if(m_lifecycleAcceptance) {
        std::uint64_t frame=0;std::vector<std::uint32_t> pixels;
        if(paused) m_main->GetGuestDevices().Snapshot(frame,pixels);
        m_lifecycleAcceptance->Checkpoint(generation,state,frame);
    }
    moco::uwp::diagnostics::Emit("lifecycle","M9 checkpoint generation="+std::to_string(generation)+"; active="+std::to_string(state.active)+
        "; paused="+std::to_string(paused)+"; required="+std::to_string(state.required)+"; acknowledged="+std::to_string(state.acknowledged)+"; error="+std::to_string(state.error));
    if(!complete && generation) {m_main->GetGuestDevices().CancelSuspendSession(generation);moco::uwp::diagnostics::Emit("lifecycle","M9 checkpoint FAILED or cancelled; no pause approval");}
    moco::uwp::diagnostics::Flush();
}
void DirectXPage::LoadInternalState(IPropertySet^ state)
{
    moco::uwp::TraceProcess("resume.page.enter");
    if(!m_main) return;
    moco::uwp::TraceProcess("scheduler.wake.request");
    m_main->GetGuestDevices().ResumeSession();m_lifecycleSuspended=false;
    moco::uwp::TraceProcess("scheduler.wake.return");
    const auto status=m_main->GetGuestDevices().lifecycle.State();
    moco::uwp::diagnostics::Emit("lifecycle","M9 resumed generation="+std::to_string(status.resumed)+"; active="+std::to_string(status.active)+"; pauses="+std::to_string(status.pauses)+"; resumes="+std::to_string(status.resumes));
    moco::uwp::TraceProcess("resume.settings.begin");if(state->HasKey("M9Pending")) state->Remove("M9Pending");moco::uwp::TraceProcess("resume.settings.exit");
    {moco::uwp::TraceProcess("graphics.lock.wait");critical_section::scoped_lock lock(m_main->GetCriticalSection());moco::uwp::TraceProcess("graphics.validate.begin");m_deviceResources->ValidateDevice();moco::uwp::TraceProcess("graphics.validate.exit");}
    moco::uwp::TraceProcess("render.start.begin","visible="+std::to_string(m_windowVisible));
    if(m_windowVisible) m_main->StartRenderLoop();
    moco::uwp::TraceProcess("render.start.exit","visible="+std::to_string(m_windowVisible));
    if(m_lifecycleAcceptance) m_lifecycleAcceptance->Resuming(m_main->GetGuestDevices().lifecycle.State());
    moco::uwp::TraceProcess("resume.page.exit");
}

// Manipuladores de eventos da janela.

void DirectXPage::OnVisibilityChanged(CoreWindow^ sender, VisibilityChangedEventArgs^ args)
{
	m_windowVisible = args->Visible;
    moco::uwp::TraceProcess("window.visibility","visible="+std::to_string(m_windowVisible));
    if(m_windowVisible && m_lifecycleSuspended) moco::uwp::TraceProcess("window.visible.awaiting-resume-hook");
	if (m_windowVisible && !m_lifecycleSuspended)
	{
		m_main->StartRenderLoop();
	}
	else
	{
		m_main->GetGuestDevices().PushInput({moco::uwp::HostInput::Kind::FocusLost,0,0,0,false});
		m_main->StopRenderLoop();
	}
}

// Manipuladores de eventos DisplayInformation.

void DirectXPage::OnDpiChanged(DisplayInformation^ sender, Object^ args)
{
	if (!m_main) return;
	critical_section::scoped_lock lock(m_main->GetCriticalSection());
	// ObservaÃ§Ã£o: o valor de LogicalDpi recuperado aqui pode nÃ£o corresponder Ã  DPI efetiva do aplicativo
	// se ele estÃ¡ sendo escalado para dispositivos de alta resoluÃ§Ã£o. Depois que o DPI Ã© definido em DeviceResources,
	// vocÃª sempre deve recuperÃ¡-la usando o mÃ©todo GetDpi.
	// Consulte DeviceResources.cpp para obter mais detalhes.
	m_deviceResources->SetDpi(sender->LogicalDpi);
	m_main->CreateWindowSizeDependentResources();
}

void DirectXPage::OnOrientationChanged(DisplayInformation^ sender, Object^ args)
{
	if (!m_main) return;
	critical_section::scoped_lock lock(m_main->GetCriticalSection());
	m_deviceResources->SetCurrentOrientation(sender->CurrentOrientation);
	m_main->CreateWindowSizeDependentResources();
}

void DirectXPage::OnDisplayContentsInvalidated(DisplayInformation^ sender, Object^ args)
{
	if (!m_main) return;
	critical_section::scoped_lock lock(m_main->GetCriticalSection());
	m_deviceResources->ValidateDevice();
}

// Chamado quando vocÃª clica no botÃ£o da barra de aplicativos.
void DirectXPage::AppBarButton_Click(Object^ sender, RoutedEventArgs^ e)
{
	// Use a barra de aplicativos se ela for apropriada para seu aplicativo. Crie a barra de aplicativos, 
	// depois preencha os manipuladores de eventos (como este).
}

void DirectXPage::OnPointerPressed(Object^ sender, PointerEventArgs^ e)
{
	// Quando o ponteiro for pressionado, comece a acompanhar o seu movimento.
	QueueGuestPointer(e, true, true);
}

void DirectXPage::OnPointerMoved(Object^ sender, PointerEventArgs^ e)
{
	// Atualize o cÃ³digo de rastreamento de ponteiro.
	if (m_main != nullptr)
	{
		QueueGuestPointer(e, false, false);
	}
}

void DirectXPage::OnPointerReleased(Object^ sender, PointerEventArgs^ e)
{
	// Interrompa o acompanhamento do movimento do ponteiro quando o ponteiro for liberado.
	QueueGuestPointer(e, true, false);
}

void DirectXPage::OnCompositionScaleChanged(SwapChainPanel^ sender, Object^ args)
{
	if (!m_main) return;
	critical_section::scoped_lock lock(m_main->GetCriticalSection());
	m_deviceResources->SetCompositionScale(sender->CompositionScaleX, sender->CompositionScaleY);
	m_main->CreateWindowSizeDependentResources();
}

void DirectXPage::OnSwapChainPanelSizeChanged(Object^ sender, SizeChangedEventArgs^ e)
{
	if (!m_main) return;
	critical_section::scoped_lock lock(m_main->GetCriticalSection());
	m_deviceResources->SetLogicalSize(e->NewSize);
	m_main->CreateWindowSizeDependentResources();
}

void DirectXPage::OnDisplayHostSizeChanged(Object^ sender, SizeChangedEventArgs^ e)
{
    // Panel layout is controlled by XAML; framebuffer fitting is shared with input.
    (void)sender;(void)e;
}

void DirectXPage::ResetGuestFocus() {
    m_guestKeyboardFocused=false;m_pointerBoundary.Reset();if(m_main)m_main->GetGuestDevices().ResetInput();
}
void DirectXPage::OnHostPointerPressed(Object^,Windows::UI::Xaml::Input::PointerRoutedEventArgs^ e) {
    auto object=dynamic_cast<Windows::UI::Xaml::DependencyObject^>(e->OriginalSource);
    for(auto parent=object;parent;parent=Windows::UI::Xaml::Media::VisualTreeHelper::GetParent(parent))if(parent==swapChainPanel)return;
    ResetGuestFocus();
}
void DirectXPage::OnHostFocusChanged(Object^,RoutedEventArgs^) {ResetGuestFocus();}
bool DirectXPage::QueueGuestPointer(PointerEventArgs^ e, bool button, bool pressed)
{
    if (m_scriptedInput || !m_main) return false;
    critical_section::scoped_lock lock(m_main->GetCriticalSection());
    const auto size = m_deviceResources->GetLogicalSize();
    if (size.Width <= 0 || size.Height <= 0) return false;
    const auto point = e->CurrentPoint;
    int x=0,y=0;
    bool lost=false;
    if(!m_pointerBoundary.Map(size.Width,size.Height,point->Position.X,point->Position.Y,x,y,lost)) {if(lost)ResetGuestFocus();return false;}
    if(button && pressed) {auto page=this;Dispatcher->RunAsync(CoreDispatcherPriority::High,ref new DispatchedHandler([page]{page->m_guestKeyboardFocused=page->Focus(Windows::UI::Xaml::FocusState::Pointer);if(!page->m_guestKeyboardFocused)moco::uwp::TraceProcess("input.page-focus.failed");}));}
    return m_main->GetGuestDevices().PushInput({
        button ? moco::uwp::HostInput::Kind::PointerButton : moco::uwp::HostInput::Kind::PointerMove,
        static_cast<std::uint32_t>(point->Properties->PointerUpdateKind),
        x,y,pressed });
}
void DirectXPage::OnGuestKeyDown(CoreWindow^ sender, KeyEventArgs^ e)
{
    if(e->VirtualKey==Windows::System::VirtualKey::GamepadB || e->VirtualKey==Windows::System::VirtualKey::GoBack) {e->Handled=true;return;}
    if(terminalCommand->FocusState!=Windows::UI::Xaml::FocusState::Unfocused)return;
    if(terminalPanel->Visibility==Windows::UI::Xaml::Visibility::Collapsed && !sessionButton->IsEnabled) e->Handled=true;
    if(e->KeyStatus.WasKeyDown) return;
    if (m_main && !m_scriptedInput && m_guestKeyboardFocused) m_main->GetGuestDevices().PushInput({moco::uwp::HostInput::Kind::Key,
        static_cast<std::uint32_t>(e->VirtualKey), 0, 0, true});
}
void DirectXPage::OnGuestActivated(CoreWindow^, WindowActivatedEventArgs^ e)
{
    moco::uwp::TraceProcess("window.activation","state="+std::to_string(static_cast<int>(e->WindowActivationState)));
    if(m_main && e->WindowActivationState==CoreWindowActivationState::Deactivated)
        ResetGuestFocus();
}
void DirectXPage::OnPointerWheel(Object^, PointerEventArgs^ e)
{
    if(QueueGuestPointer(e,false,false) && m_main && !m_scriptedInput) m_main->GetGuestDevices().PushInput({moco::uwp::HostInput::Kind::Wheel,
        static_cast<std::uint32_t>(e->CurrentPoint->Properties->MouseWheelDelta),0,0,false});
}
void DirectXPage::OnWaylandClick(Object^, Windows::UI::Xaml::RoutedEventArgs^)
{
    m_desktopRequestAccepted=false;
    if(m_distributionConsole)return;
    if(m_main && (!m_scriptedInput || m_functionalDispatch) && m_consoleSession.CanOpenDesktop()) {
        if(!moco::uwp::OpenConsoleDesktop(m_main->GetGuestDevices(),m_consoleSession)) {
            acceptanceStatus->Text=L"NÃ£o foi possÃ­vel abrir o desktop: entrada indisponÃ­vel. Aguarde a retomada da sessÃ£o.";return;
        }
        m_desktopRequestAccepted=true;moco::uwp::TraceProcess("functional.open-desktop.handler","request accepted");waylandButton->IsEnabled=false;
        terminalCommand->IsEnabled=false;terminalSend->IsEnabled=false;
        acceptanceStatus->Text=L"Abrindo a sessÃ£o desktop Linux...";
        terminalPanel->Visibility=Windows::UI::Xaml::Visibility::Collapsed;
        if(!m_functionalDispatch)EnterInteractiveDesktop();
    }
}
void DirectXPage::OnGuestKeyUp(CoreWindow^ sender, KeyEventArgs^ e)
{
    if(e->VirtualKey==Windows::System::VirtualKey::GamepadB || e->VirtualKey==Windows::System::VirtualKey::GoBack) {e->Handled=true;return;}
    if(terminalCommand->FocusState!=Windows::UI::Xaml::FocusState::Unfocused)return;
    if (m_main && !m_scriptedInput && m_guestKeyboardFocused) m_main->GetGuestDevices().PushInput({moco::uwp::HostInput::Kind::Key,
        static_cast<std::uint32_t>(e->VirtualKey), 0, 0, false});
    if(terminalPanel->Visibility==Windows::UI::Xaml::Visibility::Collapsed && !sessionButton->IsEnabled) e->Handled=true;
}



