//
// DirectXPage.xaml.h
// Declaração da classe DirectXPage.
//

#pragma once

#include "DirectXPage.g.h"

#include "Common\DeviceResources.h"
#include "Linux_XboxMain.h"
#include <atomic>
#include "../MoCoLinux/src/colinux/os/uwp/kernel/distribution_catalog.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/console_session.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/console_commands.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/pointer_boundary.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/lifecycle_acceptance.h"

namespace Linux_Xbox
{
	/// <summary>
	/// Uma página que hospeda um SwapChainPanel do DirectX.
	/// </summary>
	public ref class DirectXPage sealed
	{
	public:
		DirectXPage();
		void RequestNativeSmoke();
		void RequestKernelBoot();
        void RequestXboxAcceptance(Platform::String^ nonce,bool persistence);
        void RequestM7Probe();
        void RequestElf32Probe();
        void RequestM41Probe();
        bool TryCollectM41();
        void RequestLifecycleAcceptance();
        void RequestSessionRecovery();
        void TryAutomaticRecovery();
        void RequestLinuxSession(bool validation);
        void RequestLinuxPersistenceCheck();
        void RequestLinuxProgramTest(Platform::String^ name, bool preserveFiles);
        void RequestLinuxScriptTest(Platform::String^ script);
        void RequestQueuedLinuxTest();
		virtual ~DirectXPage();

		unsigned long long SaveInternalState(Windows::Foundation::Collections::IPropertySet^ state);
        void CompleteSuspend(unsigned long long generation,unsigned timeoutMs);
        void CancelSuspend(unsigned long long generation);
		void LoadInternalState(Windows::Foundation::Collections::IPropertySet^ state);

	private:
        void OnUsbScanClick(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnAcceptanceClick(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnAcceptancePersistenceClick(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnM41Click(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnElf32Click(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnM7Click(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnRecoveryClick(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnLifecycleAcceptanceClick(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnDashboardDepartureClick(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnDashboardReturnClick(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnCancelDashboardClick(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void OnHostPointerPressed(Platform::Object^,Windows::UI::Xaml::Input::PointerRoutedEventArgs^);
        void OnHostFocusChanged(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void ResetGuestFocus();
        void OnToggleControls(Platform::Object^,Windows::UI::Xaml::RoutedEventArgs^);
        void EnterInteractiveDesktop();
        bool m_controlsHiddenForInteraction=false;
        moco::uwp::PointerBoundary m_pointerBoundary;
        std::atomic<bool> m_guestKeyboardFocused{false};
        bool m_functionalDispatch=false,m_consoleSendAccepted=false,m_desktopRequestAccepted=false;
        moco::uwp::Utf8Stream m_consoleDecoder;
        moco::uwp::ConsoleSession m_consoleSession;
        std::shared_ptr<moco::uwp::LifecycleAcceptance> m_lifecycleAcceptance;
        bool TryQueuedXboxAcceptance();
        bool m_acceptanceActive=false;
        bool m_dashboardCollectionShown=false;
        bool m_lifecycleSuspended=false;
        void OnSessionClick(Platform::Object^, Windows::UI::Xaml::RoutedEventArgs^);
        void OnDistributionClick(Platform::Object^, Windows::UI::Xaml::RoutedEventArgs^);
        void OnWaylandClick(Platform::Object^, Windows::UI::Xaml::RoutedEventArgs^);
        void OnPointerWheel(Platform::Object^, Windows::UI::Core::PointerEventArgs^);
        void OnGuestActivated(Windows::UI::Core::CoreWindow^, Windows::UI::Core::WindowActivatedEventArgs^);
        void OnToggleTerminal(Platform::Object^, Windows::UI::Xaml::RoutedEventArgs^);
        void OnTerminalSend(Platform::Object^, Windows::UI::Xaml::RoutedEventArgs^);
        void OnTerminalKeyDown(Platform::Object^, Windows::UI::Xaml::Input::KeyRoutedEventArgs^);
        void OnTerminalTick(Platform::Object^, Platform::Object^);
        void DrainTerminal();
        Windows::UI::Xaml::DispatcherTimer^ m_terminalTimer;
        std::wstring m_terminalTranscript;
        unsigned m_terminalTestTicks = 0;
        bool m_terminalValidation = false;
        bool m_distributionSession = false;
        bool m_distributionConsole = false;
        std::vector<moco::uwp::kernel::DistributionEntry> m_distributions;
        moco::uwp::kernel::DistributionEntry m_selectedDistribution;
        void LoadDistributions();
        void OnDistributionChanged(Platform::Object^, Windows::UI::Xaml::Controls::SelectionChangedEventArgs^);

        bool m_terminalTestClicks = false;
        bool m_terminalPersistenceCheck = false;
        std::string m_terminalImportName;
        std::string m_terminalTestScript;
        std::wstring m_portalRequestId;
        std::atomic<bool> m_scriptedInput{false};
		void OnKernelBootClick(Platform::Object^ sender, Windows::UI::Xaml::RoutedEventArgs^ e);
		void OnNativeSmokeClick(Platform::Object^ sender, Windows::UI::Xaml::RoutedEventArgs^ e);
        bool QueueGuestPointer(Windows::UI::Core::PointerEventArgs^ e, bool button, bool pressed);
        void OnGuestKeyDown(Windows::UI::Core::CoreWindow^ sender, Windows::UI::Core::KeyEventArgs^ e);
        void OnGuestKeyUp(Windows::UI::Core::CoreWindow^ sender, Windows::UI::Core::KeyEventArgs^ e);
		// Manipulador de eventos de renderização de baixo nível XAML.
		void OnRendering(Platform::Object^ sender, Platform::Object^ args);

		// Manipuladores de eventos da janela.
		void OnVisibilityChanged(Windows::UI::Core::CoreWindow^ sender, Windows::UI::Core::VisibilityChangedEventArgs^ args);

		// Manipuladores de eventos DisplayInformation.
		void OnDpiChanged(Windows::Graphics::Display::DisplayInformation^ sender, Platform::Object^ args);
		void OnOrientationChanged(Windows::Graphics::Display::DisplayInformation^ sender, Platform::Object^ args);
		void OnDisplayContentsInvalidated(Windows::Graphics::Display::DisplayInformation^ sender, Platform::Object^ args);

		void OnDisplayHostSizeChanged(Platform::Object^ sender, Windows::UI::Xaml::SizeChangedEventArgs^ e);
		void AppBarButton_Click(Platform::Object^ sender, Windows::UI::Xaml::RoutedEventArgs^ e);
		void OnCompositionScaleChanged(Windows::UI::Xaml::Controls::SwapChainPanel^ sender, Object^ args);
		void OnSwapChainPanelSizeChanged(Platform::Object^ sender, Windows::UI::Xaml::SizeChangedEventArgs^ e);

		// Rastreie nossa entrada independente em um thread de trabalho de segundo plano.
		Windows::Foundation::IAsyncAction^ m_inputLoopWorker;
		Windows::UI::Core::CoreIndependentInputSource^ m_coreInput;

		// Funções de manipulação de entrada independente.
		void OnPointerPressed(Platform::Object^ sender, Windows::UI::Core::PointerEventArgs^ e);
		void OnPointerMoved(Platform::Object^ sender, Windows::UI::Core::PointerEventArgs^ e);
		void OnPointerReleased(Platform::Object^ sender, Windows::UI::Core::PointerEventArgs^ e);

		// Recursos usados para renderizar o conteúdo do DirectX na tela de fundo da página XAML.
		std::shared_ptr<DX::DeviceResources> m_deviceResources;
		std::unique_ptr<Linux_XboxMain> m_main; 
		bool m_windowVisible;
	};
}



