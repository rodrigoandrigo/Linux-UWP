# M12 — áudio PCM Linux com saída UWP

O executor nativo passa a oferecer reprodução OSS em `/dev/dsp` e `/dev/dsp0`, com saída no endpoint padrão do XAudio2. As vozes, fila PCM e adaptação da ABI ficam no host; o LKL continua fornecendo VFS, descritores auxiliares e os demais serviços existentes. Os clientes Linux usam `open`, `write`/`writev`, `ioctl`, `poll`/`ppoll` e `epoll` normais.

## Integração

- `HostPcm` cria engine e vozes XAudio2 em uma thread MTA própria. Criação, configuração, submissão, consulta e destruição ocorrem nessa thread. O callback de áudio apenas atualiza estados atômicos, sem chamar LKL, emitir logs ou alocar memória.
- A fila copia os bytes do guest antes de submeter ao host. Os buffers permanecem vivos até `OnBufferEnd` ou a conclusão de `DestroyVoice`. Nenhum ponteiro Linux fica retido no callback.
- `DescriptorIdentity` retém a voz. Dup, fork, CLONE_FILES, exec/CLOEXEC e pins de operações bloqueadas usam os mecanismos existentes. O adaptador compartilhado de prontidão de rede foi extraído para `kernel_host_io.h` e também atende áudio, incluindo LT, ET e ONESHOT.
- Uma fila cheia cede pelo escalonador cooperativo. Drenagem tem uma condição específica de espera: escrita novamente disponível não significa que todos os frames foram consumidos. Sinais interrompem as esperas; `SA_RESTART` continua aplicável à escrita.
- O fechamento explícito da última descrição bloqueante drena pelo mesmo escalonador e libera o número do fd antes de esperar. O pin mantém a voz até terminar, protegendo um novo descritor que reutilize o mesmo número. Fechamento não bloqueante, término do processo e cancelamento da sessão podem descartar áudio pendente; clientes que exigem conclusão devem usar `SNDCTL_DSP_SYNC`.
- O boot cria o nó de caractere 14:3 e o alias na raiz temporária. O disco `/home` e seu conteúdo não são recriados pela preparação de áudio. O adaptador reconhece os caminhos absolutos `/dev/dsp` e `/dev/dsp0`; outros aliases e abertura relativa por diretório ainda não são adaptados.

## Contrato de reprodução

PCM intercalado U8 e S16_LE, mono ou estéreo, de 8.000 a 192.000 Hz. O padrão OSS é U8, mono, 8.000 Hz. O XAudio2 faz a conversão para o formato do endpoint. Escritas devem conter frames completos. Formatos, taxas e canais inválidos retornam `EINVAL`; reconfiguração com áudio pendente retorna `EBUSY`.

São atendidos RESET, SYNC, POST, SPEED, STEREO, CHANNELS, SETFMT/GETFMTS, GETBLKSIZE, SETFRAGMENT, GETOSPACE, NONBLOCK/FIONBIO, GETCAPS, GETTRIGGER/SETTRIGGER, GETOPTR, GETODELAY, OSS_GETVERSION e consultas READ_RATE/READ_BITS/READ_CHANNELS. Operações não implementadas retornam erro. Não há captura, mmap de áudio ou mixer OSS.

Cada sessão admite até oito streams. Cada stream admite até 64 buffers pendentes, com capacidade configurável de 2 a 16 fragmentos de 64 a 16.384 bytes; o padrão é 8 × 4.096 bytes. `GETOPTR` informa bytes efetivamente consumidos pela voz, sem avançar enquanto o engine está suspenso. `GETOSPACE` e prontidão consideram tanto a capacidade em bytes quanto o limite de buffers.

Falhas de criação retornam `ENODEV` e registram o HRESULT. Falhas críticas do engine/voz produzem `POLLERR` e `EIO`; o cliente pode fechar e abrir novamente. Esta entrega não promete recuperação transparente de áudio já enfileirado após perda do endpoint.

## Suspensão e logs

Os hooks existentes `UserDevices::SuspendSession`, `ResumeSession` e cancelamento da suspensão também controlam áudio. `StopEngine` preserva fila, estado das vozes e posição; `StartEngine` continua a reprodução. A geração impede que um cancelamento antigo retome uma suspensão mais recente. Esses hooks são serializados, sem adicionar papéis ao protocolo de checkpoint do desktop.

Streams abertos durante a pausa também começam suspensos. O áudio não é serializado no disco nem reproduzido novamente após nova abertura do processo. Os registros de inicialização, abertura e contagem consumida no fechamento usam o callback e o arquivo em `ApplicationData::Current->LocalFolder` já configurados pelo aplicativo. Os callbacks de tempo real não escrevem arquivos.

## Validação reproduzível

```powershell
./tools/Test-LinuxAudio.ps1
./tools/Test-LinuxNotifications.ps1 -NoBuild
./tools/Test-LinuxNetwork.ps1 -NoBuild
./tools/Test-M8Preparation.ps1 -NoBuild
./tools/Test-M94Functional.ps1 -NoBuild
./tools/Test-M95Recovery.ps1 -NoBuild
./tools/Build-XboxAcceptancePackage.ps1 -Milestone M12
```

O teste de áudio executa um probe direto do renderer e dez casos em ELF Linux real, com musl e TLS por software: reprodução, prontidão, erros, herança, pthreads, sinais, pins, formatos, exec e fechamento cooperativo. O probe direto verifica consumo de 32.768 bytes, congelamento da posição durante suspensão, retomada, abertura durante pausa, reset, limite de oito streams e liberação dos recursos. O caso Linux de reprodução verifica consumo de 131.072 bytes, além dos demais casos de fluxo e erros.

Todos os samples submetidos nos testes são PCM S16_LE zero, ou seja, silêncio. O sucesso comprova transporte, consumo e continuidade no renderer XAudio2 do PC; não comprova audição, execução em AppContainer ou saída física no Xbox. Não se alteram volume, mute ou dispositivos padrão do sistema.

Os resultados estão em `validation/m12-all-validation.json` e `validation/m12-summary.json`. A compilação Debug x64 e os scripts de auditoria verificam assinatura, hashes, correspondência com os arquivos atuais, dependências PE/ELF/perfis e rejeição de cinco pacotes adulterados.

## Pacote e limites

`AppPackages/M12/Linux-Xbox_M12_1.0.0.0_x64_Debug.msix` é assinado com o certificado de desenvolvimento existente, sem importar certificado. Inclui os runtimes C++/UCRT Debug e as bibliotecas Linux já usadas pelo projeto. Não depende de pacote framework externo. `xaudio2_9.dll` é uma API do sistema Windows/UWP, assim como D3D11 e Winsock; não é uma biblioteca redistribuível privada a copiar para o pacote. Não há dependência de GDK ou de um servidor de áudio instalado no PC.

Esta etapa fornece a ponte OSS de reprodução. Ainda faltam ALSA `/dev/snd`, integração/empacotamento de PulseAudio ou PipeWire e seus clientes, captura, mixagem/controladores Linux e uma aceitação física de saída de áudio, latência e suspensão no Xbox. Aplicativos que usam exclusivamente ALSA/PulseAudio/PipeWire não passam a reproduzir automaticamente por esta ponte. A próxima etapa é adaptar a API escolhida pelos aplicativos reais a este transporte e coletar a aceitação no console.

Referências da plataforma: [XAudio2 no UWP](https://learn.microsoft.com/en-us/windows/uwp/gaming/adding-audio-to-the-marble-maze-sample), [preservação do grafo ao parar o engine](https://learn.microsoft.com/en-us/windows/win32/api/xaudio2/nf-xaudio2-ixaudio2-stopengine), [APIs presentes nos dispositivos Windows](https://learn.microsoft.com/en-us/uwp/win32-and-com/win32-apis). A ABI OSS usada pelo teste vem do `include/uapi/linux/soundcard.h` do kernel preparado neste checkout.
