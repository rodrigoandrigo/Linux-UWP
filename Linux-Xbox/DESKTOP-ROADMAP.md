# Desktop Linux no Xbox: lacunas e próxima implementação

Avaliação de 23/12/2026, baseada no código deste checkout e nos logs locais.
Atualização: M1 foi implementado para threads joinable cooperativas. Consulte
[M1-THREADS.md](M1-THREADS.md) para contrato, testes, evidências e limites.
M2 também foi implementado: [M2-FILE-MAPPINGS.md](M2-FILE-MAPPINGS.md).
M3 integra o loader real da musl, TLS/DTV dinâmico e dlopen/dlclose, mantendo o linker eager anterior: [M3-ELF-DYNAMIC.md](M3-ELF-DYNAMIC.md).
A integração usa a musl portada e módulos perfilados; glibc e compatibilidade geral de distribuição não são estabelecidas por M3.
M4 integra libweston/Pixman, clientes XDG reais e saída/entrada UWP:
[M4-COMPOSITOR.md](M4-COMPOSITOR.md). M5 integra uma sessão mínima com Files,
Editor, Terminal/BusyBox e serviço supervisionado de preferências/abertura:
[M5-DESKTOP-SESSION.md](M5-DESKTOP-SESSION.md). A validação de hardware continua
em M6; recursos globais, rede/áudio e compatibilidade adicional permanecem abertos.
M6 agora tem preparação de pacote assinado autocontido, logs callback/LocalFolder,
preflight, driver funcional e coleta por Device Portal:
[M6-XBOX-ACCEPTANCE.md](M6-XBOX-ACCEPTANCE.md). Isso não estabelece execução
nem aceitação no console; os critérios de hardware continuam pendentes.
M9.5 implementa recuperação em nova abertura usando o disco M9 existente, aplicativos, tema e rascunho: [M9.5-SESSION-RECOVERY.md](M9.5-SESSION-RECOVERY.md). A aceitação da recuperação em hardware continua pendente.
M10 amplia o executor para 64 tarefas e integra inotify/signalfd: [M10-TASKS-NOTIFICATIONS.md](M10-TASKS-NOTIFICATIONS.md). O escalonamento permanece cooperativo e a validação desses novos componentes no Xbox continua pendente.
M11 integra rede externa por Winsock, IPv4/IPv6, TCP/UDP e resolução DNS da musl pelo host: [M11-EXTERNAL-NETWORK.md](M11-EXTERNAL-NETWORK.md). A execução da rede no Xbox ainda exige coleta de hardware.
M12 integra reprodução PCM OSS (`/dev/dsp`) ao XAudio2 UWP, fila, prontidão e hooks de suspensão: [M12-UWP-AUDIO.md](M12-UWP-AUDIO.md). ALSA, servidores de áudio e aceitação física no Xbox permanecem pendentes.
M13 integra a ABI ALSA de reprodução/controle e a libasound compartilhada ao backend UWP existente: [M13-ALSA.md](M13-ALSA.md). A aceitação física no Xbox, captura e servidores de áudio continuam pendentes.
M14 integra FAT12/16/32, VFAT/MSDOS e NTFS3 no kernel, com imagem de dados adicional em `/mnt/data` e preservação de `/home`: [M14-FAT-NTFS3.md](M14-FAT-NTFS3.md). Mídia física e validação no Xbox permanecem pendentes.
As lacunas e o diagnóstico abaixo registram o estado anterior às implementações.
Não houve instalação, registro de pacote, importação de certificado ou teste no Xbox.
As antigas declarações de escopo em `PORTING.txt` são registros históricos.

## Resultado da análise

A etapa M1 definida nesta avaliação foi **VM compartilhada e grupos de threads Linux, com um teste
real de `pthread_create`/`pthread_join` usando a musl já portada**. O ponto de
partida é o escalonador cooperativo existente, não um segundo escalonador.

M1–M5 foram implementados dentro dos contratos documentados. A sessão local
mínima já usa o compositor integrado e aplicativos úteis. O próximo marco de
aceitação é M6, com medição/validação no Xbox mediante uma etapa autorizada;
a autorização atual continua excluindo instalação de pacote.

Hoje existe um kernel LKL funcional, um runtime limitado para programas Linux
recompilados e um transporte gráfico. Um desktop completo ainda precisa de
compatibilidade de aplicações, servidor gráfico, bibliotecas, serviços de sessão
e integração com as restrições do Xbox. Trocar apenas a imagem do disco exige
resolver antes o carregamento e a ABI dos executáveis dessa imagem.

O desktop mostrado no README principal do MoCoLinux pertence ao caminho Windows
com `linux.sys`, VcXsrv e renderização doador por WGL/virglrenderer. O projeto
Linux-Xbox compila o port `os/uwp`; esse desktop original ainda precisa de uma
integração própria com o runtime e com os serviços permitidos ao aplicativo.

Neste plano, o alvo é uma sessão gráfica local com compositor padrão, várias
aplicações independentes, terminal, gerenciador de arquivos, entrada, persistência,
rede e áudio. A compatibilidade com binários de distribuições sem recompilação
continua sendo uma exigência adicional de ABI/carregamento; o runtime atual
depende de ELFs preparados e dos respectivos perfis `.moco`.

## Base comprovada e limites da evidência

- Builds UWP Debug e Release x64 concluídos.
- Boot LKL 6.12, `uname`, operações reais de VFS, execução ELF, estado de fork e
  encerramento limpo comprovados pelo diagnóstico de console Windows.
- 22/22 scripts CLI passaram, incluindo processos, futex, sinais, PTY/BusyBox,
  descritores, memória anônima compartilhada e sockets Unix.
- A tarefa anterior também validou 14 grupos nativos e nove cenários simulados
  de transporte Device Portal. Os resultados estão em `validation/summary.json`.
- Build UWP, diagnóstico desktop e servidor Portal simulado são evidências
  distintas. Nesta sessão não se validou execução no AppContainer ou no console.

Para esta análise foi compilado um diagnóstico estático com a musl e executado
em uma cópia descartável de `LinuxHomeSeed.img`, pelo host LKL existente:

```text
desktop-gap: pthread_create=11 (Resource temporarily unavailable)
desktop-gap: file_shared_mmap=95 (Not supported)
SCRIPT status=0; exit=0; exec=1; mount=0; unmount=0; sync=0; flush=0
```

Fonte e log: `validation/desktop-gap-probe.c` e
`validation/desktop-gap-probe.log`. A instalação feita por esse diagnóstico é
de um ELF dentro da cópia da imagem Linux, sem registrar um aplicativo Windows.
O erro de pthread deve ser lido junto ao código: a musl solicita flags de
threads que `DecodeClone` rejeita; ele não comprova falta de RAM no host.

## O que falta

| Área | Situação atual no código | Trabalho necessário |
| --- | --- | --- |
| Threads e VM | `DecodeClone` rejeita `CLONE_VM`, `CLONE_SIGHAND`, `CLONE_THREAD` e pilha alternativa. `getpid` e `gettid` usam a mesma identidade. Futex e clear-TID já existem para o modelo atual. | Compartilhar toda a VM do processo entre threads, separar TGID/TID e estado por thread, aceitar pilhas/TLS distintos e completar saída/join/sinais de grupo. |
| Executáveis e bibliotecas | `StageElf` aceita ET_EXEC e rejeita ET_DYN, PT_DYNAMIC e PT_INTERP. Há limite de ELF de 16 MiB e 128 pontos de syscall perfilados. PT_TLS estático já tem suporte. | Carregamento de PIE/ELF dinâmico, interpretador, bibliotecas, relocação e metadados por módulo. Definir uma política explícita de compatibilidade com musl/glibc e binários recompilados. |
| Memória por arquivo e IPC gráfico | `mmap` aceita apenas anônimo privado/compartilhado; compartilhamento anônimo é publicado nas trocas cooperativas. SCM_RIGHTS já existe. | `MAP_SHARED`/`MAP_PRIVATE` por arquivo, identidade do backing independente do descritor, offsets, coerência, truncamento, vida útil e `msync`; memfd/shm e operações de fd necessárias às bibliotecas gráficas. |
| Servidor gráfico | `desktop.c` desenha uma interface e lista arquivos. O framebuffer sintético aceita linhas BGRA e o host apresenta uma imagem 1280×720 via Direct2D. | Compositor/servidor real e protocolo de janelas. Implementar backend para saída/entrada UWP, foco, composição de várias superfícies, apresentação atômica e redimensionamento. |
| Entrada e terminal | Teclado/ponteiro e PTY já têm caminhos funcionais. O dispositivo de entrada e o framebuffer são adaptadores sintéticos. | ABI/ioctls e eventos suficientes para o backend escolhido; layout de teclado, texto, repetição, cursor, foco, controle/gamepad conforme a interface e job control completo. |
| Rootfs e sessão | A imagem de 16 MiB é montada em `/home` como Minix. `/bin` recebe terminal, fixtures e BusyBox. O kernel usa `mem=64M`. | Rootfs reproduzível com bibliotecas, fontes, locales, aplicativos e serviços da sessão; dimensionar a imagem a partir desse conteúdo. Definir bootstrap e persistência de `/etc`, `/usr` e dados do usuário. |
| Rede externa e áudio | O backend de sockets só aceita AF_UNIX; INET/IPV6 estão desativados no build. Não foi encontrado um backend de áudio Linux→UWP neste port. | Transporte de rede externo, DNS, integração com o host e testes; ponte de áudio, buffering, latência e suspensão. Capabilities do manifesto, isoladamente, não fornecem essas pontes. |
| Recursos e ciclo de vida | O escalonador tem oito slots; a VM mantém snapshots por processo. Há limites próprios de imagem/mapeamento e uma tentativa de boot por processo host. | Orçamento global incluindo LKL, stacks, snapshots, buffers e GPU; métricas de cópia/latência; tratamento de OOM, suspensão, retomada e desligamento persistente. |
| Xbox | Há scripts de transporte e diagnósticos, mas não há evidência atual de hardware. | Verificar no console APIs, execução RX, FS/TLS, limites, entrada, apresentação e desempenho. Essa validação fica para uma etapa autorizada separadamente. |

### Evidências principais no código

| Constatação | Local |
| --- | --- |
| Rejeição de VM/threads/pilhas alternativas | `../MoCoLinux/src/colinux/os/uwp/user/native_elf.cpp`, `DecodeClone`, linhas 489–522 |
| Bancos por tarefa e oito slots | Mesmo arquivo, `NativeTask` e `RunScheduled`, a partir das linhas 418 e 548 |
| PID/TID ainda equivalentes | `../MoCoLinux/src/colinux/os/uwp/user/native_process_state.h`, linhas 25–27 |
| Flags realmente solicitadas pela musl | `.native-kernel/musl-source/src/thread/pthread_create.c`, linhas 243–245 e 355, no cache de MoCoLinux |
| mmap apenas anônimo | `../MoCoLinux/src/colinux/os/uwp/user/user_syscalls.cpp`, linhas 53–63 |
| Formatos ELF rejeitados | `../MoCoLinux/src/colinux/os/uwp/user/elf_stage.cpp`, linhas 33 e 42 |
| Perfil e tamanho do executável | `../MoCoLinux/src/colinux/os/uwp/kernel/elf_exec.cpp`, `LoadExecImage` e `DecodeExecProfile` |
| Socket apenas AF_UNIX e framebuffer sintético | `../MoCoLinux/src/colinux/os/uwp/kernel/kernel_syscalls.cpp`, linhas 497–499 e 1181 em diante |
| Rootfs, memória e inicializador atual | `../MoCoLinux/src/colinux/os/uwp/kernel/kernel_boot.cpp`, `RunKernel` |
| Rede e opções do kernel | `../MoCoLinux/src/colinux/os/uwp/kernel/build_kernel.sh` |

## Sequência proposta

```mermaid
flowchart LR
    A[Base LKL validada] --> B[M1 VM compartilhada e pthreads]
    B --> C[M2 mmap por arquivo e shm]
    C --> D[M3 loader e userspace reproduzível]
    D --> E[M4 compositor e clientes gráficos]
    E --> F[M5 sessão com aplicativos e serviços]
    F --> G[M6 aceitação no Xbox]
    B --> H[Recursos e ciclo de vida]
    D --> I[Rede externa e áudio]
    H --> G
    I --> G
```

Essa é a ordem de integração; medições de recursos acompanham cada marco.
O marco M1 pode continuar usando executáveis estáticos preparados. Ele não
depende de implementar primeiro o loader dinâmico nem um compositor.

Para M4, a referência proposta é **Wayland com composição por CPU e saída pelo
presenter existente**. Weston/libweston oferece separação entre backend e
renderer, além de renderer Pixman por software; a viabilidade do port deve ser
demonstrada com as bibliotecas efetivamente compiladas. Seu backend DRM depende
de serviços que este port ainda não oferece. Consulte a
[documentação oficial de backends e renderers do Weston](https://wayland.pages.freedesktop.org/weston/toc/running-weston.html).

O primeiro objetivo gráfico será um compositor padrão com dois clientes reais,
entrada/foco e captura dos pixels compostos. Isso estabelece uma sessão gráfica
inicial; a aceitação do desktop completo também exige aplicativos e serviços de
M5, rede/áudio e os testes de recursos. A aceleração 3D Linux/Mesa e a
compatibilidade X11 via Xwayland devem ter critérios próprios.

O protocolo Wayland usa descritores para pools `wl_shm` que o servidor mapeia.
Isso conecta diretamente M2 ao transporte gráfico, além dos sockets Unix e
SCM_RIGHTS já existentes. Referências:
[protocolo wl_shm](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_shm_pool)
e [semântica de mmap](https://man7.org/linux/man-pages/man2/mmap.2.html).

## Próxima implementação: M1 — VM compartilhada e pthreads

### Entrega

Um programa estático recompilado com a musl existente deve criar e juntar
threads reais na ABI Linux, com memória de processo comum, pilhas e TLS
independentes. A primeira entrega mantém o escalonamento cooperativo em uma
thread Windows. Paralelismo em várias threads host e preempção geral exigem
trabalho posterior; um laço de CPU sem pontos de troca ainda é uma limitação a
medir e resolver antes da aceitação do desktop.

### Alterações previstas, em ordem

1. **Separar processo, VM e thread.** Refatorar `NativeTask`/`NativeProgram` e o
   estado de VM existente para uma identidade compartilhável de espaço de
   endereços. Threads do mesmo grupo compartilham código, dados, heap e todos os
   mapeamentos, inclusive MAP_PRIVATE. `fork` mantém a semântica de cópia atual.
   Compartilhar somente objetos `NativeSharedMapping` não cobre esse contrato.
2. **Suportar entrada em pilha de thread.** Estender `DecodeClone`, a montagem do
   contexto e os limites usados em save/resume para o RSP fornecido pelo filho.
   Validar stack, guard pages, alinhamento e ponteiros TID antes de publicar a
   thread. Revisar `native_entry_x64.asm` e as transições Windows/Linux sem
   reutilizar os limites da pilha inicial para todas as threads.
3. **Implementar grupos e identidades.** TGID comum em `getpid`, TID próprio em
   `gettid`; disposições de sinais compartilhadas e máscara/pending direcionado,
   TLS e clear-TID por thread. Reaproveitar o compartilhamento de descritores e
   cwd que `KernelSyscalls` já oferece. Não duplicar tabelas de arquivos ou MMU.
4. **Integrar futex e encerramento.** Reusar filas, deadlines, clocks e cancelamento
   existentes. A chave de futex privado deve identificar a VM compartilhada,
   não cada TID. Publicar clear-TID antes do wake; distinguir saída de thread,
   `exit_group` e saída da thread inicial com outras ainda vivas. Threads não
   devem gerar os eventos de filho usados para `waitpid` de processos.
5. **Atender ao caminho real da musl.** Tratar corretamente o conjunto de flags
   solicitado por `pthread_create`, inclusive VM/SIGHAND/THREAD, SETTLS,
   PARENT_SETTID, CHILD_CLEARTID, compartilhamentos e flags legadas ignoradas pelo
   Linux. Validar também erros e rollback. As interações de `fork`/`exec` em grupo
   multithread devem receber suporte testado ou rejeição explícita e íntegra
   durante este marco; sua compatibilidade completa permanece no caminho para M5.

Contratos de referência: [clone/clone3](https://man7.org/linux/man-pages/man2/clone.2.html)
e a musl 1.2.6 presente no cache local. O código de futex atual já passou nos
testes; a tarefa é estender identidade e integração com VM/grupos.

### Critérios de aceite por scripts, sem instalação

- Novo `Test-LinuxThreads.ps1 -CliOnly`, integrado ao agregador existente após
  aprovação, com fonte C usando pthreads da musl, sem simular sucesso em syscalls.
- `pthread_create` e `pthread_join` retornam zero; threads compartilham globais,
  heap e mapeamentos privados do processo, com stacks/errno/`__thread` distintos.
- Mesmo `getpid`, `gettid` diferentes; retorno do filho e escritas TID corretos.
- Mutex, condição, join e término exercitam futex privado, wake e clear-TID sem
  espera perdida, incluindo timed waits e interrupção por sinal suportada.
- Modificações de mapeamento e proteção vistas pelo grupo; stack inválida,
  guard page, falha de alocação e limite de tarefas têm erros/rollback verificáveis.
- Saída de uma thread preserva as demais; `exit_group` encerra o grupo. Sinais e
  encerramento preservam FS/GS e o estado Windows nas transições.
- Criação/join repetidos reutilizam slots e liberam stacks/TLS; registrar pico
  de memória e bytes copiados por troca. Preservar um limite explícito durante
  esse teste; dimensioná-lo posteriormente com medições de aplicativos gráficos.
- Os 22 testes CLI atuais, boot LKL, testes nativos e builds Debug/Release x64
  continuam passando. Usar imagens descartáveis e conferir sync/unmount/flush.

Os logs devem informar capacidades não implementadas, sinais de término,
contadores de trocas e falhas. Um teste cooperativo aprovado não estabelece
preempção, paralelismo host ou compatibilidade geral de uma distribuição.

## Aceitação futura no Xbox

Registrar `MemoryManager.AppMemoryUsageLimit` e uso real, capacidades de
FS/TLS/FSGSBASE, proteção RX, disponibilidade das APIs, entrada e desempenho de
apresentação. Os limites dependem do contexto de execução e da categoria do
aplicativo; a documentação da Microsoft também distingue execução com debugger.
Referências: [recursos UWP no Xbox](https://learn.microsoft.com/en-us/previous-versions/windows/uwp/xbox-apps/system-resource-allocation)
e [VirtualProtectFromApp/codeGeneration](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualprotectfromapp).

Essa verificação exige execução real futura no console. Ela não foi realizada
nem agendada por esta análise e não bloqueia a implementação e os testes CLI de
M1 no PC. A autorização atual permanece restrita a trabalho sem instalar pacote.



