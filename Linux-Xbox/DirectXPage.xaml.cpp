//
// DirectXPage.xaml.cpp
// Implementação da classe DirectXPage.
//

#include "pch.h"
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
void DirectXPage::OnTerminalSend(Object^, RoutedEventArgs^)
{
    if (!terminalCommand->IsEnabled || !m_main) return;
    const std::wstring text(terminalCommand->Text->Data());
    // UTF-8 console input; command editing remains in the XAML text control.
    const int count = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string input(static_cast<std::size_t>(count), '\0');
    if (count) WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &input[0], count, nullptr, nullptr);
    input += '\n';
    if (input.size() > 255) { terminalOutput->Text += "\nComando excede 254 bytes UTF-8."; return; }
    if (m_main->GetGuestDevices().FeedConsole(input)) terminalCommand->Text = "";
}
void DirectXPage::OnTerminalKeyDown(Object^ sender, Windows::UI::Xaml::Input::KeyRoutedEventArgs^ e)
{
    if (e->Key == Windows::System::VirtualKey::Enter) { e->Handled = true; OnTerminalSend(sender, nullptr); }
}
void DirectXPage::DrainTerminal()
{
    const auto output = m_main->GetGuestDevices().TakeConsoleOutput();
    if (output.empty()) return;
    const int count = MultiByteToWideChar(CP_UTF8, 0, output.data(), static_cast<int>(output.size()), nullptr, 0);
    std::wstring text(static_cast<std::size_t>(count), L'\0');
    if (count) MultiByteToWideChar(CP_UTF8, 0, output.data(), static_cast<int>(output.size()), &text[0], count);
    m_terminalTranscript += text;
    if (m_terminalTranscript.size() > 65536) m_terminalTranscript.erase(0, m_terminalTranscript.size() - 65536);
    terminalOutput->Text = ref new Platform::String(m_terminalTranscript.c_str());
    terminalScroll->ChangeView(nullptr, terminalScroll->ScrollableHeight, nullptr);
}
void DirectXPage::OnTerminalTick(Object^, Object^)
{
    if(m_acceptanceActive) {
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
    acceptancePersistenceButton->IsEnabled = false;
    nativeSmokeButton->IsEnabled = false;
    kernelBootButton->IsEnabled = false;
    diagnosticPanel->Visibility = Windows::UI::Xaml::Visibility::Collapsed;
    terminalCommand->IsEnabled = true; terminalSend->IsEnabled = true; waylandButton->IsEnabled = true;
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
    if (!validation) m_main->GetGuestDevices().FeedConsole("uname\ndesktop\n");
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
        const std::wstring image = local + (page->m_terminalValidation ? L"\\linux-home-validation.img" : L"\\linux-home.img");
        const std::wstring seed = std::wstring(Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data()) + L"\\Assets\\LinuxHomeSeed.img";
        const bool copied = CopyFileFromAppW(seed.c_str(), image.c_str(), TRUE) != FALSE;
        const DWORD copyError = copied ? ERROR_SUCCESS : GetLastError();
        moco::uwp::kernel::KernelBootResult result;
        moco::uwp::kernel::SetKernelLogFile((local + L"\\linux-kernel-session.log").c_str());
        if (copied || copyError == ERROR_FILE_EXISTS || copyError == ERROR_ALREADY_EXISTS) {
            const std::wstring userspace = std::wstring(Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data()) + L"\\Assets\\LinuxUserspace\\busybox.elf";
            moco::uwp::kernel::ExecImage bundled;
            const auto loaded = moco::uwp::kernel::LoadHostExecPackage(userspace.c_str(), (userspace + L".moco").c_str(), bundled);
            const std::wstring loader=std::wstring(Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data())+L"\\Assets\\LinuxUserspace\\ld-musl-x86_64.so.1";
            moco::uwp::kernel::ExecImage interpreter;
            const auto loaderStatus=loaded?loaded:moco::uwp::kernel::LoadHostExecPackage(loader.c_str(),(loader+L".moco").c_str(),interpreter);
            moco::uwp::kernel::GraphicsBundle graphics;
            const std::wstring graphicsPath=std::wstring(Windows::ApplicationModel::Package::Current->InstalledLocation->Path->Data())+L"\\Assets\\LinuxGraphics";
            const auto graphicsStatus=loaderStatus?loaderStatus:moco::uwp::kernel::LoadHostGraphicsBundle(graphicsPath.c_str(),graphics);
            if (!loaded && !loaderStatus && !graphicsStatus) result = moco::uwp::kernel::RunLinuxSession(page->m_main->GetGuestDevices(), image.c_str(), nullptr, nullptr, &bundled,&interpreter,&graphics);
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
               << L"; exit=" << result.terminalExit << L"; syscalls=" << result.terminalSyscalls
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
    kernelBootStatus->Text = "Iniciando kernel Linux...";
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
    nativeSmokeStatus->Text = "Executando ELF de teste...";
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

	// Registre manipuladores de eventos para o ciclo de vida da página.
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
	// É possível criar recursos dependentes do dispositivo.
	m_deviceResources = std::make_shared<DX::DeviceResources>();
	m_deviceResources->SetSwapChainPanel(swapChainPanel);

	m_main = std::unique_ptr<Linux_XboxMain>(new Linux_XboxMain(m_deviceResources));
	// Registre nosso SwapChainPanel para obter eventos de ponteiro de entrada independentes
	auto workItemHandler = ref new WorkItemHandler([this] (IAsyncAction ^)
	{
		// A CoreIndependentInputSource gerará eventos de ponteiro para os tipos de dispositivo especificados em qualquer thread em que é criada.
		m_coreInput = swapChainPanel->CreateCoreIndependentInputSource(
			Windows::UI::Core::CoreInputDeviceTypes::Mouse |
			Windows::UI::Core::CoreInputDeviceTypes::Touch |
			Windows::UI::Core::CoreInputDeviceTypes::Pen
			);

		// Registre-se para eventos de ponteiros, os quais serão gerados no thread em segundo plano.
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
}

DirectXPage::~DirectXPage()
{
	// Interrompa a renderização e o processamento de eventos em destruição.
	m_main->StopRenderLoop();
	if (m_coreInput != nullptr) m_coreInput->Dispatcher->StopProcessEvents();
}

// Salva o estado atual do aplicativo para eventos de suspensão e de encerramento.
unsigned long long DirectXPage::SaveInternalState(IPropertySet^ state)
{
    if(!m_main) return 0;
    m_lifecycleSuspended=true;
    const auto generation=m_main->GetGuestDevices().SuspendSession();
    try {
    m_main->StopRenderLoop();
    {critical_section::scoped_lock lock(m_main->GetCriticalSection());m_deviceResources->Trim();}
    state->Insert("M9Pending",Windows::Foundation::PropertyValue::CreateBoolean(true));
    moco::uwp::diagnostics::Emit("lifecycle","M9 suspend requested generation="+std::to_string(generation));
    return generation;
    } catch(...) {CancelSuspend(generation);throw;}
}
void DirectXPage::CancelSuspend(unsigned long long generation)
{
    if(m_main && generation) m_main->GetGuestDevices().lifecycle.Resume(generation);
}
void DirectXPage::CompleteSuspend(unsigned long long generation,unsigned timeoutMs)
{
    if(!m_main) return;
    auto& lifecycle=m_main->GetGuestDevices().lifecycle;
    const bool complete=lifecycle.Wait(generation,timeoutMs);const auto state=lifecycle.State();
    const bool paused=complete && state.active && state.phase==moco::uwp::SessionLifecycle::Phase::Paused;
    moco::uwp::diagnostics::Emit("lifecycle","M9 checkpoint generation="+std::to_string(generation)+"; active="+std::to_string(state.active)+
        "; paused="+std::to_string(paused)+"; required="+std::to_string(state.required)+"; acknowledged="+std::to_string(state.acknowledged)+"; error="+std::to_string(state.error));
    if(!complete && generation) {lifecycle.Resume(generation);moco::uwp::diagnostics::Emit("lifecycle","M9 checkpoint FAILED or cancelled; no pause approval");}
    moco::uwp::diagnostics::Flush();
}
void DirectXPage::LoadInternalState(IPropertySet^ state)
{
    if(!m_main) return;
    m_main->GetGuestDevices().ResumeSession();m_lifecycleSuspended=false;
    const auto status=m_main->GetGuestDevices().lifecycle.State();
    moco::uwp::diagnostics::Emit("lifecycle","M9 resumed generation="+std::to_string(status.resumed)+"; active="+std::to_string(status.active)+"; pauses="+std::to_string(status.pauses)+"; resumes="+std::to_string(status.resumes));
    if(state->HasKey("M9Pending")) state->Remove("M9Pending");
    {critical_section::scoped_lock lock(m_main->GetCriticalSection());m_deviceResources->ValidateDevice();}
    if(m_windowVisible) m_main->StartRenderLoop();
}

// Manipuladores de eventos da janela.

void DirectXPage::OnVisibilityChanged(CoreWindow^ sender, VisibilityChangedEventArgs^ args)
{
	m_windowVisible = args->Visible;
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
	// Observação: o valor de LogicalDpi recuperado aqui pode não corresponder à DPI efetiva do aplicativo
	// se ele está sendo escalado para dispositivos de alta resolução. Depois que o DPI é definido em DeviceResources,
	// você sempre deve recuperá-la usando o método GetDpi.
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

// Chamado quando você clica no botão da barra de aplicativos.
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
	// Atualize o código de rastreamento de ponteiro.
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

void DirectXPage::QueueGuestPointer(PointerEventArgs^ e, bool button, bool pressed)
{
    if (m_scriptedInput) return;
    if (!m_main) return;
    critical_section::scoped_lock lock(m_main->GetCriticalSection());
    const auto size = m_deviceResources->GetLogicalSize();
    if (size.Width <= 0 || size.Height <= 0) return;
    const auto point = e->CurrentPoint;
    int x=0,y=0;
    if(!moco::uwp::DesktopPointer(size.Width,size.Height,point->Position.X,point->Position.Y,x,y,button && !pressed)) return;
    m_main->GetGuestDevices().PushInput({
        button ? moco::uwp::HostInput::Kind::PointerButton : moco::uwp::HostInput::Kind::PointerMove,
        static_cast<std::uint32_t>(point->Properties->PointerUpdateKind),
        x,y,pressed });
}
void DirectXPage::OnGuestKeyDown(CoreWindow^ sender, KeyEventArgs^ e)
{
    if(e->VirtualKey==Windows::System::VirtualKey::GamepadB || e->VirtualKey==Windows::System::VirtualKey::GoBack) {e->Handled=true;return;}
    if(terminalPanel->Visibility==Windows::UI::Xaml::Visibility::Collapsed && !sessionButton->IsEnabled) e->Handled=true;
    if(e->KeyStatus.WasKeyDown) return;
    if (m_main && !m_scriptedInput) m_main->GetGuestDevices().PushInput({moco::uwp::HostInput::Kind::Key,
        static_cast<std::uint32_t>(e->VirtualKey), 0, 0, true});
}
void DirectXPage::OnGuestActivated(CoreWindow^, WindowActivatedEventArgs^ e)
{
    if(m_main && e->WindowActivationState==CoreWindowActivationState::Deactivated)
        m_main->GetGuestDevices().PushInput({moco::uwp::HostInput::Kind::FocusLost,0,0,0,false});
}
void DirectXPage::OnPointerWheel(Object^, PointerEventArgs^ e)
{
    QueueGuestPointer(e,false,false);
    if(m_main && !m_scriptedInput) m_main->GetGuestDevices().PushInput({moco::uwp::HostInput::Kind::Wheel,
        static_cast<std::uint32_t>(e->CurrentPoint->Properties->MouseWheelDelta),0,0,false});
}
void DirectXPage::OnWaylandClick(Object^, Windows::UI::Xaml::RoutedEventArgs^)
{
    if(m_main) {
        m_main->GetGuestDevices().FeedConsole("session\n");
        terminalPanel->Visibility=Windows::UI::Xaml::Visibility::Collapsed;
    }
}
void DirectXPage::OnGuestKeyUp(CoreWindow^ sender, KeyEventArgs^ e)
{
    if(e->VirtualKey==Windows::System::VirtualKey::GamepadB || e->VirtualKey==Windows::System::VirtualKey::GoBack) {e->Handled=true;return;}
    if (m_main && !m_scriptedInput) m_main->GetGuestDevices().PushInput({moco::uwp::HostInput::Kind::Key,
        static_cast<std::uint32_t>(e->VirtualKey), 0, 0, false});
    if(terminalPanel->Visibility==Windows::UI::Xaml::Visibility::Collapsed && !sessionButton->IsEnabled) e->Handled=true;
}



