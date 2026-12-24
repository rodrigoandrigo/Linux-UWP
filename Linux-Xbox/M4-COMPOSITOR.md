# M4 — Wayland/libweston com transporte UWP

O compositor usa **libweston 10.0.1, libweston-desktop, Pixman 0.42.2,
Wayland 1.22.0 e libxkbcommon 1.5.0**, ligados à musl portada em M3.
`wayland_compositor.c` implementa a política de janelas e adapta a plataforma;
o scene graph, clipping, composição alpha, damage, frame callbacks, foco,
seat e protocolos XDG são os mecanismos upstream. Os dois clientes são
processos Linux independentes usando `libwayland-client`, `xdg-shell` e `wl_shm`.

## Caminho de execução

```mermaid
flowchart LR
  A[Clientes XDG/wl_shm] -->|Unix + SCM_RIGHTS| B[libweston-desktop]
  B --> C[libweston + Pixman]
  C -->|quadro BGRA atômico| D[UserDevices]
  D --> E[FramebufferPresenter Direct2D]
  E --> F[SwapChainPanel UWP]
  G[Teclado e ponteiro UWP] --> D
  D -->|event0 privado| H[Seat libweston]
  H --> A
```

O adaptador estende o backend headless/Pixman existente com uma pequena API de
plugin de apresentação. O renderer entrega os pixels reais; o host não desenha
ou combina as janelas. A imagem completa de 1280×720 é validada e copiada antes
de uma única publicação, sob o mutex já usado por `UserDevices::Snapshot`.
Dimensões, versão, pitch e ponteiros inválidos são rejeitados antes da publicação.
O antigo transporte por linhas continua disponível para os programas anteriores.

O boot valida todos os ELF/perfis do bundle antes de iniciar a sessão e reutiliza
`InstallExecImage` para disponibilizá-los no VFS volátil. O kernel usa seu próprio
`CONFIG_FILE_LOCKING` para o lock do socket Wayland. A aquisição exposta pelo
frontend é não bloqueante; não há espera bloqueante no thread do escalonador.
`SO_PEERCRED` reutiliza as credenciais do Unix socket, com snapshot do PID do
processo nativo em socketpair/connect/listen e cópia no mesmo ponto do kernel.
O PID permanece correto após fork, fechamento do peer e aceitação tardia;
não há uma segunda tabela de conexões no host.

## Buffers compartilhados

Os pools aceitos precisam de `memfd_create(MFD_ALLOW_SEALING)` e
`F_SEAL_SHRINK`. M4 acrescenta `F_SEAL_SHRINK`/`F_SEAL_SEAL` à identidade do
descritor já compartilhada por dup, fork e SCM_RIGHTS. `ftruncate` não pode
encolher um memfd selado. Outros tipos de seal continuam sem suporte.

O servidor Wayland verifica o seal e o tamanho antes de mapear, e verifica o
tamanho novamente ao receber `wl_shm_pool.resize`. Usa o fallback de remapeamento
portável upstream. Assim, o port não depende de substituir um alias de seção
Windows em um signal handler SIGBUS. Pools comuns sem seal são rejeitados com
erro de protocolo; isto é uma restrição explícita de compatibilidade do port.

## Uso

Prepare LKL, musl e BusyBox conforme [BUILDING.md](BUILDING.md). Depois:

```powershell
./MoCoLinux/src/colinux/os/uwp/kernel/Prepare-LklKernel.ps1 -UseGit
./Linux-Xbox/tools/Build-LinuxCompositor.ps1
./Linux-Xbox/tools/Test-LinuxCompositor.ps1 -CliOnly -NoBuildDependencies
```

As fontes têm URLs e SHA256 em `graphics-sources.lock.json`. Dependências são
compiladas por LLVM para Linux/musl; o scanner Wayland é uma ferramenta Windows
de build. MSYS2 fornece make/GCC para o LKL, Meson, Ninja, pkgconf e as
dependências Windows do scanner (Expat e libffi). Nenhum gerenciador instala
dependências automaticamente. O destino de staging é `.native-kernel`, e o
bundle gerado fica em `Assets/LinuxGraphics`, com perfis, hashes e licenças.

Na aplicação, inicie Linux e use o comando `wayland` para a cena M4.
O botão **Abrir desktop** agora inicia a sessão M5 pelo comando `session`.
O terminal aguarda o compositor e volta ao prompt após seu encerramento.
Esc encerra a sessão gráfica. Clique seleciona e eleva a janela; o botão
central solicita movimento; o direito solicita resize; R alterna maximização
nos clientes de demonstração e Q fecha o cliente selecionado.

O teclado usa um keymap US explícito, com letras, números, pontuação, Shift,
Control, Alt, Super, Caps Lock, funções e navegação. O transporte entrega
movimento absoluto, três botões e roda vertical. Perda de foco/visibilidade e
overflow da fila liberam teclas e botões para evitar estados presos.

## Validação e limites

`Test-LinuxCompositor.ps1` executa o kernel pelo probe CLI, injeta eventos somente
em `UserDevices` e verifica eventos recebidos pelos clientes. Não usa a área de
trabalho, teclado ou mouse do usuário. A cena inicial compara pixels de regiões
opacas, transparentes e sobrepostas, e é salva em `validation/m4-scene.bmp`.
O mesmo quadro pode ser lido pelo teste Direct2D/WARP, que compara todos os pixels
RGB após apresentação. Os testes negativos cobrem contenção de flock, EFAULT e
EINVAL na apresentação, pools sem seal, tamanho excessivo e resize inseguro.
O script exige configure/ack, frame callbacks, troca de foco, teclas, modificadores,
roda, resize, maximização, desconexão dos clientes, reap e shutdown do kernel.
Também executa o comando `wayland` no terminal, encerra a sessão com Esc e exige
o retorno normal ao prompt. Evidências locais: `validation/m4-summary.json`,
`m4-runtime.log`, `m4-shell.log`, `m4-native-tests.log` e os logs dos builds x64.

Resultado local: 40 verificações dos dois fluxos gráficos, 15 grupos nativos
(incluindo o quadro real no WARP) e seis regressões CLI aprovados: Messages,
UnixSockets, Epoll, Threads, FileMappings e MuslLoader. Debug e Release x64
compilaram com código de saída zero. Os hashes dos 31 arquivos gráficos e da
musl nos dois layouts correspondem aos runtimes validados. O relatório reunido
está em `validation/m4-final-validation.json`.

A saída tem resolução fixa e é escalada para o viewport UWP, preservando a
proporção existente. M4 não oferece DRM, aceleração Linux/Mesa, Xwayland, IME,
layouts internacionais ou uma sessão completa de aplicativos/serviços M5.
O código ELF continua sendo código confiável perfilado, com escalonamento
cooperativo e os limites de tarefas e memória de M1/M2. Testes CLI e WARP no PC
não substituem execução no AppContainer nem aceitação no hardware Xbox (M6).
Nenhum pacote ou certificado é instalado pelos scripts desta etapa.

Referências upstream: [Weston backends e renderers](https://wayland.pages.freedesktop.org/weston/toc/running-weston.html),
[wl_shm](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_shm_pool).
