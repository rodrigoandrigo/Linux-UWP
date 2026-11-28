#pragma once

#include "Common\StepTimer.h"
#include "Common\DeviceResources.h"
#include "../../MoCoLinux/src/colinux/os/uwp/user/user_devices.h"
#include "../../MoCoLinux/src/colinux/os/uwp/user/user_syscalls.h"
#include "../../MoCoLinux/src/colinux/os/uwp/user/framebuffer_presenter.h"

// Renderiza conteúdo Direct2D e 3D na tela.
namespace Linux_Xbox
{
	class Linux_XboxMain : public DX::IDeviceNotify
	{
	public:
		Linux_XboxMain(const std::shared_ptr<DX::DeviceResources>& deviceResources);
		~Linux_XboxMain();
		void CreateWindowSizeDependentResources();
		void StartTracking() {}
		void TrackingUpdate(float positionX) { m_pointerLocationX = positionX; }
		void StopTracking() {}
		bool IsTracking() { return false; }
		void StartRenderLoop();
		void StopRenderLoop();
		Concurrency::critical_section& GetCriticalSection() { return m_criticalSection; }
		moco::uwp::UserDevices& GetGuestDevices() { return m_guestDevices; }
		moco::uwp::UserSyscalls& GetGuestSyscalls() { return m_guestSyscalls; }
        HRESULT ExportRenderedFrame(const wchar_t* path);

		// IDeviceNotify
		virtual void OnDeviceLost();
		virtual void OnDeviceRestored();

	private:
		void ProcessInput();
		void Update();
		bool Render();

		moco::uwp::UserDevices m_guestDevices;
		moco::uwp::UserMmu m_guestMemory;
		moco::uwp::UserSyscalls m_guestSyscalls;
		moco::uwp::FramebufferPresenter m_framebufferPresenter;

		// Ponteiro armazenado em cache para recursos de dispositivo.
		std::shared_ptr<DX::DeviceResources> m_deviceResources;

		// TODO: substitua pelos seus próprios renderizadores de conteúdo.

		Windows::Foundation::IAsyncAction^ m_renderLoopWorker;
		Concurrency::critical_section m_criticalSection;

		// Temporizador do loop de renderização.
		DX::StepTimer m_timer;

		// Rastreie a posição atual do ponteiro de entrada.
		float m_pointerLocationX;
	};
}

