# M13 — ALSA sobre a saída UWP

A sessão Linux passa a oferecer `/dev/snd/controlC0` e `/dev/snd/pcmC0D0p`. O dispositivo PCM atende a ABI ALSA x86-64 e usa o mesmo `HostPcm` da saída OSS/XAudio2. Não há outro renderer, escalonador ou tabela de descritores.

## Componentes

- `alsa_abi.h` define estruturas com largura fixa, verificadas por `static_assert` contra o layout Linux x64. Os testes C também verificam tamanhos e constantes usando os headers UAPI preparados do Linux.
- `AlsaPcm` implementa negociação HW_REFINE/HW_PARAMS, SW_PARAMS, estados OPEN/SETUP/PREPARED/RUNNING/PAUSED/DRAINING/XRUN, transferência WRITEI_FRAMES, STATUS/STATUS_EXT, DELAY e SYNC_PTR. O fallback SYNC_PTR permite que a `alsa-lib` trabalhe sem mmap de status/controle.
- Formatos anunciados: U8 e S16_LE, acesso RW_INTERLEAVED, um ou dois canais, taxas de 8.000 a 192.000 Hz. Períodos de 32 a 8.192 frames, de dois a 16 períodos inteiros e buffer de até 65.536 frames, limitado também a 262.144 bytes. Máscaras e intervalos são refinados em conjunto; configurações incompatíveis retornam erro.
- PREPARE, START, PAUSE, DROP, DRAIN e HW_FREE controlam a mesma fila PCM. Underrun é exposto como XRUN/EPIPE e pode ser recuperado por `snd_pcm_recover`. O estado ALSA é separado da pausa global do engine UWP, que preserva os buffers e a posição através dos hooks existentes.
- `poll`/`ppoll` e `epoll` reutilizam a prontidão de transportes host. `avail_min`, ET e ONESHOT são respeitados. Drenagem usa a condição de espera existente para fila vazia. O WRITEI bloqueante usa os pins existentes e permite EINTR/SA_RESTART sem perder a descrição durante fechamento/reutilização do número do fd.
- O controle informa identificação da placa UWP, dispositivo PCM de reprodução e lista vazia de controles de mixer. Não são anunciados controles de volume Linux inexistentes.

Antes do início de uma voz, pequenas escritas são agrupadas em um buffer privado limitado pela capacidade negociada. Isso permite acumular frames até `start_threshold` sem esgotar o limite de 64 buffers do XAudio2. A memória só é exposta ao renderer depois de se tornar imutável; callbacks continuam usando apenas sinalização atômica.

## Biblioteca real e disponibilidade na sessão

`Build-LinuxAlsa.ps1` compila a **alsa-lib 1.2.13** como biblioteca compartilhada para a musl já portada, com os plugins internos de PCM/control `hw`. O download tem SHA256 fixado; o build não executa `make install`. A biblioteca não foi substituída por uma implementação de teste de `snd_pcm_*`.

O pacote contém `Assets/LinuxAlsa/libasound.so.2`, seu perfil ELF/FS, a licença LGPL 2.1 e um manifesto de hashes. O carregamento do bundle existente instala a biblioteca em `/lib/libasound.so.2` na raiz Linux temporária. O boot cria os nós ALSA e `/usr/share/alsa/alsa.conf`, com `default` e `hw:0,0` apontando para a saída UWP. Isso não recria o disco persistente `/home`.

A biblioteca usa o loader musl e os perfis existentes. Não depende de ALSA instalada no Windows, servidor externo de áudio ou GDK. O renderer continua usando a API XAudio2 fornecida pelo sistema; os runtimes redistribuíveis e as dependências Linux ficam dentro do pacote.

## Validação

```powershell
./tools/Build-LinuxAlsa.ps1
./tools/Test-LinuxAlsa.ps1
./tools/Test-LinuxAudio.ps1 -NoBuild
./tools/Test-M8Preparation.ps1 -NoBuild
./tools/Test-M94Functional.ps1 -NoBuild
./tools/Test-M95Recovery.ps1 -NoBuild
./tools/Test-LinuxNotifications.ps1 -NoBuild
./tools/Test-LinuxNetwork.ps1 -NoBuild
./tools/Build-XboxAcceptancePackage.ps1 -Milestone M13
```

`Test-LinuxAlsa.ps1` executa nove casos com um ELF ligado dinamicamente à **libasound real**, musl e TLS por software: reprodução, controle/enumeração, prontidão, pausa, XRUN/recuperação, formatos/taxas, erros, `snd_pcm_set_params` e pequenas escritas. Mais três casos exercitam diretamente a ABI: estruturas/negativos, pthread/pin/reutilização do fd e fork/sinais/reinício do WRITEI. As bibliotecas dos testes são copiadas somente para uma imagem Linux descartável. A ABI usa ponteiros Linux copiados e validados antes de consumir PCM.

Os samples dos testes são S16_LE zero, isto é, silêncio. Consumo de frames e continuidade são verificados no renderer real do PC; não se altera o volume ou o mute do sistema. Isso não confirma saída audível no Xbox ou execução em AppContainer.

O resultado fica em `validation/m13-all-validation.json`; `validation/m13-summary.json` agrega regressões e auditoria do pacote. A auditoria exige a biblioteca ALSA, perfil, licença e manifesto, verifica seus hashes e rejeita a ausência/adulteração desses arquivos. A auditoria PE/ELF anterior continua verificando as outras dependências e a assinatura.

## Limites e próxima aceitação

Esta etapa cobre reprodução ALSA por hardware virtual e acesso intercalado. Captura, mmap PCM, acesso não intercalado, mixer/volume Linux, eventos de controle, async SIGIO, rewind/forward, associação LINK de streams e plugins externos não são implementados. Timestamp monotônico e realtime são atendidos; clock MONOTONIC_RAW não é anunciado. SW silence insertion não é emulada. O RESET simplificado reinicializa a voz em PREPARED.

O suporte não equivale a uma pilha ALSA completa de distribuição: não inclui `/proc/asound`, udev, UCM, plugins `plug`/`dmix`, PulseAudio ou PipeWire. A configuração embarcada atende a placa 0 por `default` e `hw:0,0`; descoberta por regras de distribuição e nomes de outras placas não foi estabelecida. Os caminhos de dispositivo absolutos acima são os reconhecidos pelo adaptador.

A próxima aceitação é reproduzir PCM de um aplicativo autorizado no Xbox, confirmar a saída física e medir underrun/latência e pausa/retomada no console. Depois, ampliar formatos/plugins ou integrar um servidor de áudio conforme os aplicativos escolhidos. Nenhum pacote ou certificado foi instalado nesta implementação.

Fontes: [API PCM da ALSA](https://www.alsa-project.org/alsa-doc/alsa-lib/pcm.html), [negociação de parâmetros](https://www.alsa-project.org/alsa-doc/alsa-lib/group___p_c_m___h_w___params.html), [fonte original da alsa-lib 1.2.13](https://www.alsa-project.org/files/pub/lib/alsa-lib-1.2.13.tar.bz2).
