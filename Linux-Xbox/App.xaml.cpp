//
// App.xaml.cpp
// Implementação da classe App.
//

#include "pch.h"
#include "DirectXPage.xaml.h"
#include "AcceptanceDiagnostics.h"
#include <algorithm>

using namespace Linux_Xbox;

using namespace Platform;
using namespace Windows::ApplicationModel;
using namespace Windows::ApplicationModel::Activation;
using namespace Windows::Foundation;
using namespace Windows::Foundation::Collections;
using namespace Windows::Storage;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Xaml::Controls;
using namespace Windows::UI::Xaml::Controls::Primitives;
using namespace Windows::UI::Xaml::Data;
using namespace Windows::UI::Xaml::Input;
using namespace Windows::UI::Xaml::Interop;
using namespace Windows::UI::Xaml::Media;
using namespace Windows::UI::Xaml::Navigation;
/// <summary>
/// Inicializa o objeto singleton do aplicativo.  Esta é a primeira linha de código criado
/// executado e, como tal, é o equivalente lógico de main() ou WinMain().
/// </summary>
App::App()
{
    const bool unscaled=Windows::UI::ViewManagement::ApplicationViewScaling::TrySetDisableLayoutScaling(true);
	InitializeDiagnosticLog(Windows::Storage::ApplicationData::Current->LocalFolder->Path->Data());
    moco::uwp::diagnostics::Emit("display",unscaled?"layout scaling disabled":"layout scaling request not applied");
    UnhandledException+=ref new Windows::UI::Xaml::UnhandledExceptionEventHandler([](Platform::Object^,Windows::UI::Xaml::UnhandledExceptionEventArgs^ args) {
        moco::uwp::diagnostics::Emit("exception","unhandled HRESULT="+std::to_string(args->Exception.Value));moco::uwp::diagnostics::Flush();
    });
    Windows::System::MemoryManager::AppMemoryUsageIncreased+=ref new Windows::Foundation::EventHandler<Platform::Object^>([](Platform::Object^,Platform::Object^) {
        moco::uwp::diagnostics::Emit("resources","memory usage increased; usage="+std::to_string(Windows::System::MemoryManager::AppMemoryUsage)+"; limit="+std::to_string(Windows::System::MemoryManager::AppMemoryUsageLimit));
    });
    Windows::System::MemoryManager::AppMemoryUsageLimitChanging+=ref new Windows::Foundation::EventHandler<Windows::System::AppMemoryUsageLimitChangingEventArgs^>([](Platform::Object^,Windows::System::AppMemoryUsageLimitChangingEventArgs^ args) {
        moco::uwp::diagnostics::Emit("resources","memory limit changing; old="+std::to_string(args->OldLimit)+"; new="+std::to_string(args->NewLimit));moco::uwp::diagnostics::Flush();
    });
	InitializeComponent();
	Suspending += ref new SuspendingEventHandler(this, &App::OnSuspending);
	Resuming += ref new EventHandler<Object^>(this, &App::OnResuming);
}

/// <summary>
/// Chamado quando o aplicativo é iniciado normalmente pelo usuário final.  Outros pontos de entrada
/// serão usados quando o aplicativo é iniciado para abrir um arquivo específico, para exibir
/// resultados da pesquisa e assim por diante.
/// </summary>
/// <param name="e">Detalhes sobre a solicitação e o processo de inicialização.</param>
void App::OnLaunched(Windows::ApplicationModel::Activation::LaunchActivatedEventArgs^ e)
{
    moco::uwp::TraceProcess("activation.launched","previousExecutionState="+std::to_string(static_cast<int>(e->PreviousExecutionState)));
    Windows::UI::ViewManagement::ApplicationView::GetForCurrentView()->SetDesiredBoundsMode(Windows::UI::ViewManagement::ApplicationViewBoundsMode::UseCoreWindow);
#if _DEBUG
	if (IsDebuggerPresent())
	{
		DebugSettings->EnableFrameRateCounter = false;
	}
#endif

	auto rootFrame = dynamic_cast<Frame^>(Window::Current->Content);

	// Não repita a inicialização do aplicativo quando a Janela já tiver conteúdo,
	// apenas verifique se a janela está ativa
	if (rootFrame == nullptr)
	{
        Windows::UI::Core::SystemNavigationManager::GetForCurrentView()->BackRequested+=
            ref new Windows::Foundation::EventHandler<Windows::UI::Core::BackRequestedEventArgs^>([](Platform::Object^,Windows::UI::Core::BackRequestedEventArgs^ args) {args->Handled=true;});
		// Criar um Quadro para agir como o contexto de navegação e associá-lo a
		// uma chave SuspensionManager
		rootFrame = ref new Frame();

		rootFrame->NavigationFailed += ref new Windows::UI::Xaml::Navigation::NavigationFailedEventHandler(this, &App::OnNavigationFailed);

		// Coloque o quadro na Janela atual
		Window::Current->Content = rootFrame;
	}

	if (rootFrame->Content == nullptr)
	{
		// Quando a pilha de navegação não for restaurada, navegar para a primeira página,
		// configurando a nova página passando as informações necessárias como um parâmetro
		// parâmetro
		rootFrame->Navigate(TypeName(DirectXPage::typeid), e->Arguments);
	}

	if (m_directXPage == nullptr)
	{
		m_directXPage = dynamic_cast<DirectXPage^>(rootFrame->Content);
	}

	if (e->PreviousExecutionState == ApplicationExecutionState::Terminated)
	{
        moco::uwp::TraceProcess("activation.new-instance","terminated previous process; no guest session resumed");
	}
	
	// Verifique se a janela atual está ativa
	Window::Current->Activate();
	if (e->Arguments == "native-smoke") m_directXPage->RequestNativeSmoke();
	if (e->Arguments == "kernel-boot") m_directXPage->RequestKernelBoot();
    if(e->Arguments=="xbox-acceptance") m_directXPage->RequestXboxAcceptance(nullptr,false);
    if(e->Arguments=="xbox-m41") m_directXPage->RequestM41Probe();
    if(e->Arguments=="xbox-elf32") m_directXPage->RequestElf32Probe();
    if(e->Arguments=="xbox-m7") m_directXPage->RequestM7Probe();
    if(e->Arguments=="xbox-m95") m_directXPage->RequestSessionRecovery();
    if(e->Arguments=="xbox-m9") m_directXPage->RequestLifecycleAcceptance();
    if(e->Arguments=="xbox-acceptance-persistence") m_directXPage->RequestXboxAcceptance(nullptr,true);
    if (e->Arguments == "linux-session") m_directXPage->RequestLinuxSession(false);
    if (e->Arguments == "linux-session-test") m_directXPage->RequestLinuxSession(true);
    if (e->Arguments == "linux-persistence-test") m_directXPage->RequestLinuxPersistenceCheck();
    const std::wstring arguments = e->Arguments->Data();
    const std::wstring scriptPrefix = L"linux-script-test:";
    if (arguments.compare(0, scriptPrefix.size(), scriptPrefix) == 0)
        m_directXPage->RequestLinuxScriptTest(ref new Platform::String(arguments.substr(scriptPrefix.size()).c_str()));
    const std::wstring importPrefix = L"linux-import-test:", readPrefix = L"linux-import-read:";
    if (arguments.compare(0, importPrefix.size(), importPrefix) == 0)
        m_directXPage->RequestLinuxProgramTest(ref new Platform::String(arguments.substr(importPrefix.size()).c_str()), false);
    if (arguments.compare(0, readPrefix.size(), readPrefix) == 0)
        m_directXPage->RequestLinuxProgramTest(ref new Platform::String(arguments.substr(readPrefix.size()).c_str()), true);
    if (arguments.empty() && !m_directXPage->TryCollectM41()) {m_directXPage->RequestQueuedLinuxTest();}
}
/// <summary>
/// Chamado quando a execução do aplicativo está sendo suspensa.  O estado do aplicativo é salvo
/// sem saber se o aplicativo será encerrado ou retomado com o conteúdo
/// da memória ainda intacto.
/// </summary>
/// <param name="sender">A fonte da solicitação de suspensão.</param>
/// <param name="e">Detalhes sobre a solicitação de suspensão.</param>
void App::OnFileActivated(Windows::ApplicationModel::Activation::FileActivatedEventArgs^ e)
{
    auto frame=dynamic_cast<Frame^>(Window::Current->Content);
    if(!frame) {
        Windows::UI::Core::SystemNavigationManager::GetForCurrentView()->BackRequested+=ref new Windows::Foundation::EventHandler<Windows::UI::Core::BackRequestedEventArgs^>([](Platform::Object^,Windows::UI::Core::BackRequestedEventArgs^ args){args->Handled=true;});
        frame=ref new Frame();frame->NavigationFailed+=ref new Windows::UI::Xaml::Navigation::NavigationFailedEventHandler(this,&App::OnNavigationFailed);Window::Current->Content=frame;
    }
    if(!frame->Content)frame->Navigate(TypeName(DirectXPage::typeid));
    m_directXPage=dynamic_cast<DirectXPage^>(frame->Content);Window::Current->Activate();
    moco::uwp::diagnostics::Emit("usb","file activation; items="+std::to_string(e->Files->Size)+"; automatic execution=false");
}

void App::OnSuspending(Object^ sender, SuspendingEventArgs^ e)
{
    moco::uwp::TraceProcess("suspend.hook.enter");
    ++DiagnosticUi().lifecycle;
    moco::uwp::diagnostics::Emit("lifecycle","suspending");
    (void)sender;
    auto deferral=e->SuspendingOperation->GetDeferral();auto page=m_directXPage;
    if(!page) {moco::uwp::TraceProcess("suspend.no-page");moco::uwp::TraceProcess("suspend.deferral.complete.begin");moco::uwp::diagnostics::Flush();deferral->Complete();return;}
    const auto deadline=e->SuspendingOperation->Deadline.UniversalTime;
    unsigned long long generation=0;
    try {
        generation=page->SaveInternalState(ApplicationData::Current->LocalSettings->Values);
        Windows::System::Threading::ThreadPool::RunAsync(ref new Windows::System::Threading::WorkItemHandler([page,deferral,generation,deadline](Windows::Foundation::IAsyncAction^) {
            FILETIME now{};GetSystemTimeAsFileTime(&now);ULARGE_INTEGER ticks{};ticks.LowPart=now.dwLowDateTime;ticks.HighPart=now.dwHighDateTime;
            const auto remaining=(deadline-static_cast<long long>(ticks.QuadPart))/10000-150;
            const unsigned timeout=remaining<=0?0:static_cast<unsigned>((std::min)(remaining,3000LL));
            try {page->CompleteSuspend(generation,timeout);}
            catch(...) {moco::uwp::TraceProcess("suspend.checkpoint.exception");page->CancelSuspend(generation);moco::uwp::diagnostics::Emit("lifecycle","M9 checkpoint worker exception");moco::uwp::diagnostics::Flush();}
            moco::uwp::TraceProcess("suspend.deferral.complete.begin");
            deferral->Complete();
        }));
    } catch(...) {moco::uwp::TraceProcess("suspend.setup.exception");page->CancelSuspend(generation);moco::uwp::diagnostics::Emit("lifecycle","M9 suspend setup failed");moco::uwp::diagnostics::Flush();deferral->Complete();}
}

/// <summary>
/// Invocado quando a execução do aplicativo é retomada.
/// </summary>
/// <param name="sender">A origem da solicitação de retomada.</param>
/// <param name="args">Detalhes sobre a solicitação de retomada.</param>
void App::OnResuming(Object ^sender, Object ^args)
{
    // Persist before touching the page, render lock or guest scheduler.
    moco::uwp::TraceProcess("resume.hook.enter");
    if(m_resumeWatchdog) m_resumeWatchdog->Cancel();
    m_resumeWatchdog=Windows::System::Threading::ThreadPoolTimer::CreateTimer(ref new Windows::System::Threading::TimerElapsedHandler([](Windows::System::Threading::ThreadPoolTimer^) {
        const auto& trace=moco::uwp::SharedProcessDiagnostics();if(trace)trace->Watchdog();
    }),Windows::Foundation::TimeSpan{80000000});
    ++DiagnosticUi().lifecycle;
    moco::uwp::diagnostics::Emit("lifecycle","resuming");
	(void) sender; // Parâmetro não usado
	(void) args; // Parâmetro não usado

    try {
        if(m_directXPage) m_directXPage->LoadInternalState(ApplicationData::Current->LocalSettings->Values);
        else moco::uwp::TraceProcess("resume.no-page");
        moco::uwp::TraceProcess("resume.hook.exit");
    } catch(Platform::Exception^ error) {moco::uwp::TraceProcess("resume.hook.exception","HRESULT="+std::to_string(error->HResult));throw;}
    catch(...) {moco::uwp::TraceProcess("resume.hook.exception","native exception");throw;}
}

/// <summary>
/// Chamado quando ocorre uma falha na Navegação para uma determinada página
/// </summary>
/// <param name="sender">O Quadro com navegação com falha</param>
/// <param name="e">Detalhes sobre a falha na navegação</param>
void App::OnNavigationFailed(Platform::Object ^sender, Windows::UI::Xaml::Navigation::NavigationFailedEventArgs ^e)
{
	throw ref new FailureException("Failed to load Page " + e->SourcePageType.Name);
}


