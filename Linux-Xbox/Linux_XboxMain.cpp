#include "pch.h"
#include "Linux_XboxMain.h"
#include "Common\DirectXHelper.h"
#include <fileapifromapp.h>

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
    Microsoft::WRL::ComPtr<ID3D11Texture2D> source, staging;
    HRESULT hr = resource.As(&source);
    if (FAILED(hr)) return hr;
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM || desc.SampleDesc.Count != 1 ||
        !desc.Width || !desc.Height || desc.Width > 8192 || desc.Height > 8192) return E_NOTIMPL;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0; desc.MiscFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = m_deviceResources->GetD3DDevice()->CreateTexture2D(&desc, nullptr, &staging);
    if (FAILED(hr)) return hr;
    auto context = m_deviceResources->GetD3DDeviceContext();
    context->CopyResource(staging.Get(), source.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) return hr;
    HANDLE file = CreateFileFromAppW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { hr = HRESULT_FROM_WIN32(GetLastError()); context->Unmap(staging.Get(), 0); return hr; }
#pragma pack(push, 1)
    struct FileHeader { WORD bfType; DWORD bfSize; WORD reserved1, reserved2; DWORD bfOffBits; };
#pragma pack(pop)
    static_assert(sizeof(FileHeader) == 14, "BMP file header");
    FileHeader header{};
    BITMAPINFOHEADER info{};
    header.bfType = 0x4d42; header.bfOffBits = sizeof(header) + sizeof(info);
    header.bfSize = header.bfOffBits + desc.Width * desc.Height * 4;
    info.biSize = sizeof(info); info.biWidth = desc.Width; info.biHeight = -static_cast<LONG>(desc.Height);
    info.biPlanes = 1; info.biBitCount = 32; info.biCompression = BI_RGB;
    info.biSizeImage = desc.Width * desc.Height * 4;
    auto write = [file](const void* data, DWORD bytes) {
        DWORD count = 0;
        return WriteFile(file, data, bytes, &count, nullptr) && count == bytes;
    };
    bool valid = write(&header, sizeof(header)) && write(&info, sizeof(info));
    for (unsigned y = 0; valid && y < desc.Height; ++y)
        valid = write(static_cast<const unsigned char*>(mapped.pData) + std::size_t(y) * mapped.RowPitch, desc.Width * 4);
    hr = valid ? S_OK : E_FAIL;
    CloseHandle(file);
    context->Unmap(staging.Get(), 0);
    return hr;
}

// Carrega e inicializa os ativos do aplicativo quando este é carregado.
Linux_XboxMain::Linux_XboxMain(const std::shared_ptr<DX::DeviceResources>& deviceResources) :
	m_guestSyscalls(m_guestMemory, &m_guestDevices),
	m_deviceResources(deviceResources), m_pointerLocationX(0.0f)
{
	// Registre-se para ser notificado se o Dispositivo for perdido ou recriado
	m_deviceResources->RegisterDeviceNotify(this);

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
    const auto drawResult = m_framebufferPresenter.Draw(m_deviceResources->GetD2DDeviceContext(),
        m_guestDevices, D2D1::RectF(0, 0, logical.Width, logical.Height),
        m_deviceResources->GetOrientationTransform2D());
    if (drawResult == D2DERR_RECREATE_TARGET) m_framebufferPresenter.Reset();
    else DX::ThrowIfFailed(drawResult);
	return true;
}

// Notifica os renderizadores de que os recursos do dispositivo precisam ser liberados.
void Linux_XboxMain::OnDeviceLost()
{
	m_framebufferPresenter.Reset();
}

// Notifica os renderizadores de que os recursos do dispositivo agora podem ser recriados.
void Linux_XboxMain::OnDeviceRestored()
{
	CreateWindowSizeDependentResources();
}


