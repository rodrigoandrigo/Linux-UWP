#include "pch.h"
#include "Linux_XboxMain.h"
#include "Common\DirectXHelper.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/framebuffer_readback.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/display_viewport.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/process_diagnostics.h"

using namespace Linux_Xbox;
using namespace Windows::Foundation;
using namespace Windows::System::Threading;
using namespace Concurrency;

HRESULT Linux_XboxMain::ExportRenderedFrame(const wchar_t* path)
{
    critical_section::scoped_lock lock(m_criticalSection);
    if (!Render()) return E_PENDING;
    Microsoft::WRL::ComPtr<ID3D11Resource> resource;
    m_deviceResources->GetBackBufferRenderTargetView()->GetResource(&resource);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> source;
    const auto hr=resource.As(&source);if(FAILED(hr)) return hr;
    return moco::uwp::ExportGpuFrame(m_deviceResources->GetD3DDevice(),m_deviceResources->GetD3DDeviceContext(),source.Get(),path);
}

// Carrega e inicializa os ativos do aplicativo quando este é carregado.
Linux_XboxMain::Linux_XboxMain(const std::shared_ptr<DX::DeviceResources>& deviceResources) :
	m_guestSyscalls(m_guestMemory, &m_guestDevices),
	m_deviceResources(deviceResources), m_pointerLocationX(0.0f)
{
	// Registre-se para ser notificado se o Dispositivo for perdido ou recriado
	m_deviceResources->RegisterDeviceNotify(this);
    m_guestDevices.Graphics().Attach(m_deviceResources->GetD3DDevice());

	// TODO: substitua isso pela inicialização do conteúdo de seu aplicativo.


	// TODO: altere as configurações do temporizador se desejar outro modo além do TimeStep variável padrão.
	// Por exemplo: para lógica de atualização de TimeStep fixo de 60 FPS, chame:
	/*
	m_timer.SetFixedTimeStep(true);
	m_timer.SetTargetElapsedSeconds(1.0 / 60);
	*/
}

Linux_XboxMain::~Linux_XboxMain()
{
	// Cancele o registro de notificação de dispositivo
	m_deviceResources->RegisterDeviceNotify(nullptr);
}

// Atualiza o estado do aplicativo quando o tamanho da janela muda (por exemplo: alteração da orientação do dispositivo)
void Linux_XboxMain::CreateWindowSizeDependentResources() 
{
    m_guestDevices.Graphics().Attach(m_deviceResources->GetD3DDevice());
	// TODO: substitua isso pela inicialização dependente do tamanho do conteúdo de seu aplicativo.
}

void Linux_XboxMain::StartRenderLoop()
{
	// Se o loop do renderizador de animação já estiver em execução, não inicie outro thread.
	if (m_renderLoopWorker != nullptr && m_renderLoopWorker->Status == AsyncStatus::Started)
	{
		return;
	}

	// Crie uma tarefa que será executada em um thread em segundo plano.
	auto workItemHandler = ref new WorkItemHandler([this](IAsyncAction ^ action)
	{
		// Calcule o quadro atualizado e o renderizador uma vez a cada intervalo de apagamento vertical.
		while (action->Status == AsyncStatus::Started)
		{
			critical_section::scoped_lock lock(m_criticalSection);
			Update();
			if (Render())
			{
				m_deviceResources->Present();
                if(const auto& trace=moco::uwp::SharedProcessDiagnostics()) trace->Presented();
			}
		}
	});

	// Execute a tarefa em um thread em segundo plano de alta prioridade dedicado.
	m_renderLoopWorker = ThreadPool::RunAsync(workItemHandler, WorkItemPriority::High, WorkItemOptions::TimeSliced);
}

void Linux_XboxMain::StopRenderLoop()
{
	if (m_renderLoopWorker != nullptr) m_renderLoopWorker->Cancel();
}

// Atualiza o estado do aplicativo uma vez por quadro.
void Linux_XboxMain::Update() 
{
	ProcessInput();

	// Atualize objetos de cena.
	m_timer.Tick([&]()
	{
		// TODO: substitua isso pelas funções de atualização do conteúdo de seu aplicativo.
	});
}

// Processe todas as entradas do usuário antes de atualizar o estado do jogo
void Linux_XboxMain::ProcessInput()
{
	// TODO: adicione a manipulação de entrada por quadro aqui.
}

// Renderiza o quadro atual de acordo com o estado atual do aplicativo.
// Retorna true se o quadro foi renderizado e estiver pronto para ser exibido.
bool Linux_XboxMain::Render() 
{
	// Não tente renderizar antes da primeira Atualização.
	if (m_timer.GetFrameCount() == 0)
	{
		return false;
	}

	auto context = m_deviceResources->GetD3DDeviceContext();

	// Redefina o visor como destino para toda a tela.
	auto viewport = m_deviceResources->GetScreenViewport();
	context->RSSetViewports(1, &viewport);

	// Redefina os destinos de renderização para a tela.
	ID3D11RenderTargetView *const targets[1] = { m_deviceResources->GetBackBufferRenderTargetView() };
	context->OMSetRenderTargets(1, targets, m_deviceResources->GetDepthStencilView());

	// Limpe o buffer de fundo e a exibição do estêncil de profundidade.
	context->ClearRenderTargetView(m_deviceResources->GetBackBufferRenderTargetView(), DirectX::Colors::Black);
	context->ClearDepthStencilView(m_deviceResources->GetDepthStencilView(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

	// Renderize os objetos da cena.
	// TODO: substitua isso pelas funções de renderização do conteúdo de seu aplicativo.

	// Present only pixels supplied through the host framebuffer transport.
	// There is no guest desktop/compositor running yet.
    const auto logical = m_deviceResources->GetLogicalSize();
    const auto desktopViewport=moco::uwp::FitDesktop(logical.Width,logical.Height);
    const auto drawResult = m_framebufferPresenter.Draw(m_deviceResources->GetD2DDeviceContext(),
        m_guestDevices, D2D1::RectF(desktopViewport.x,desktopViewport.y,desktopViewport.x+desktopViewport.width,desktopViewport.y+desktopViewport.height),
        m_deviceResources->GetOrientationTransform2D());
    if (drawResult == D2DERR_RECREATE_TARGET) m_framebufferPresenter.Reset();
    else DX::ThrowIfFailed(drawResult);
	return true;
}

// Notifica os renderizadores de que os recursos do dispositivo precisam ser liberados.
void Linux_XboxMain::OnDeviceLost()
{
    moco::uwp::TraceProcess("graphics.device.lost");
    m_guestDevices.Graphics().Attach(nullptr);
	m_framebufferPresenter.Reset();
}

// Notifica os renderizadores de que os recursos do dispositivo agora podem ser recriados.
void Linux_XboxMain::OnDeviceRestored()
{
    moco::uwp::TraceProcess("graphics.device.restored");
	CreateWindowSizeDependentResources();
}
