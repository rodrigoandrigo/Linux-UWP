# M5 — sessão desktop com aplicativos e serviços

M5 acrescenta uma sessão local ao compositor libweston/Pixman da M4. Os
aplicativos são clientes Wayland Linux independentes, compilados para a musl
portada e carregados pelo mecanismo de ELF/perfis existente. O transporte
`wl_shm`, os listeners XDG, os buffers e a entrada de M4 são compartilhados em
`wayland_client.c`/`wayland_app.h`; não há outro compositor ou escalonador.

## Aplicativos

| Aplicativo | Funções |
| --- | --- |
| MoCo Files | Lista diretórios reais, navega para Home/Documents e subdiretórios, atualiza a lista, cria `note.txt` sem sobrescrever um arquivo existente e abre documentos no editor. Seus botões também abrem/focalizam aplicativos, trocam o tema e encerram a sessão. |
| MoCo Editor | Carrega texto, insere no cursor, apaga com Backspace/Delete, navega com esquerda/direita/Home/End e salva com Ctrl+S. Ctrl+Q ou o botão X fecha a janela. Mudanças não salvas são preservadas em um arquivo de recuperação. |
| MoCo Terminal | Executa o BusyBox/ash real por PTY, com entrada pelo keymap XKB, tamanho do terminal atualizado por ioctl, texto e operações ANSI básicas de cursor/limpeza. Ctrl+C sinaliza o grupo Linux do shell; ao fechar, o grupo pertencente ao terminal é encerrado e o shell é coletado. |

A fonte de bitmap é reutilizada de `lib/fonts/font_8x8.c` do LKL fixado, com
fonte e GPL-2.0 incluídos no bundle. Os aplicativos são implementações mínimas
do projeto; não são ports de GTK, Qt, GNOME ou KDE.

O editor aceita até 16 KiB por documento, sem NUL. Preserva os bytes UTF-8,
mas a apresentação de texto é limitada aos glifos de 8 bits da fonte; não há
shaping, IME ou suporte internacional completo. O gerenciador lista até 64
entradas e mostra as que cabem na janela. O terminal mantém uma grade limitada
a 120×40 células, sem scrollback ou emulação VT completa. Não se estabelece
compatibilidade com qualquer aplicativo de terminal ou job control completo.

## Supervisão e serviços

O próprio frontend libweston supervisiona os filhos no timer/event loop já
existente. Inicia `moco-sessiond`, aguarda READY e então lança os três
aplicativos. Aplicativos fechados podem ser abertos novamente, reutilizando
slots do escalonador. Um serviço que termina é reiniciado até duas vezes;
depois a sessão encerra com erro. Não é criado um processo supervisor extra.

`moco-sessiond` fornece preferências de tema, abertura/foco de documentos,
lançamento de aplicativos e notificações com journal. Usa um socket Unix
`SOCK_SEQPACKET` no `XDG_RUNTIME_DIR` da M4 e um socketpair privado para o
supervisor. Registros têm limite de tamanho, comandos/valores são verificados
e conexões têm limite explícito. `SO_PEERCRED` valida o UID do peer contra o
UID real do LKL. M5 expõe getuid/geteuid/getgid/getegid consultando o kernel,
sem inventar identidades no frontend.

Este é um protocolo local específico da sessão, com PING `sessiond-v1`;
não implementa D-Bus, portais XDG, login/logind ou systemd. A sessão continua
sendo de um usuário e executa código confiável perfilado. As credenciais não
transformam o runtime nativo em uma fronteira de segurança.

## Persistência e encerramento

O `/home` Minix existente continua sendo o volume persistente. O bootstrap
cria Documents e os diretórios de configuração/estado se ainda não existirem:

| Caminho | Conteúdo |
| --- | --- |
| `/home/Documents/` | Arquivos do usuário |
| `/home/.config/moco/session.conf` | Tema `dark` ou `light` |
| `/home/.local/state/moco/session.log` | Journal de alterações/notificações; limitado a 64 KiB, reiniciado ao atingir o limite; GET/PING não são registrados |
| `/home/.local/state/moco/recovery.txt` | Último documento fechado com mudanças não salvas |

Preferências e documentos são gravados em arquivo temporário, sincronizados
e renomeados. Erros são apresentados na janela e não são tratados como sucesso.
Abrir outro documento não descarta alterações pendentes. O teste estabelece
persistência após desligamento limpo; não estabelece recuperação após falta
de energia. O arquivo de recuperação é único e não é um sistema de versões.

Log out encerra os aplicativos antes do serviço, recolhe os processos e retorna
ao terminal. O fechamento do terminal gráfico encerra seu grupo de processos
Linux. O boot continua usando o rootfs volátil reproduzível e o bundle
perfilado de M3/M4; M5 não instala uma distribuição dentro da imagem de dados.

Com os três aplicativos abertos, a sessão usa sete dos oito slots existentes:
terminal de comando, compositor, serviço, três aplicativos e shell BusyBox.
Resta um slot para um comando externo. O teste também executa um utilitário
externo nesse oitavo slot. Pipelines maiores e mais aplicativos exigem rever
o orçamento de tarefas; esse limite não foi aumentado artificialmente.

## Build e uso

Prepare LKL, musl e as ferramentas conforme [BUILDING.md](BUILDING.md). Execute:

```powershell
./Linux-Xbox/tools/Build-LinuxDesktop.ps1
./Linux-Xbox/tools/Test-LinuxDesktop.ps1 -CliOnly -NoBuildDependencies
```

`-NoBuildDependencies` reaproveita o prefixo gráfico já preparado. O builder
gera os ELF/perfis de supervisor, serviço e aplicativos no bundle de M4,
com hashes e licenças; reutiliza o BusyBox existente ou o prepara se faltar.
Os layouts Debug e Release copiam o mesmo runtime. Nenhum script dessa etapa
registra ou instala o pacote Windows.

Na aplicação, escolha **Iniciar Linux → Abrir desktop**, ou digite `session`
no terminal. `wayland` permanece disponível para a cena de demonstração M4,
e `desktop` mantém o diagnóstico gráfico anterior. Esc encerra a sessão pelo
compositor; os aplicativos também possuem botão de fechar e o Files oferece
Log out. O botão central move e o direito solicita resize, como na M4.

## Validação por scripts

`Test-LinuxDesktop.ps1` cria uma cópia descartável da imagem e executa dois
boots independentes, sem interagir com teclado/mouse ou janelas do usuário.
O driver injeta eventos em `UserDevices` e exige:

- Três superfícies XDG efetivamente apresentadas e pixels nos locais esperados.
- Criação pelo Files, edição e gravação de texto pela janela do Editor.
- Tema persistido, término/reinício real do serviço e reconexão dos clientes.
- Recuperação de texto não salvo, fechamento e relançamento real do Editor.
- Comandos efetivamente executados por BusyBox/PTY e arquivo lido após logout.
- Recusa de comandos, valores e pacotes inválidos, preservação das preferências,
  credenciais do peer, contenção do lock de instância e limite de tamanho do journal.
- Segundo boot lendo documentos, tema e recuperação do primeiro boot.
- Logout, coleta dos filhos, retorno ao prompt e sync/unmount/flush sem erro.
- Readback de todos os pixels RGB do quadro real pelo presenter Direct2D/WARP.

As evidências ficam em `validation/m5-summary.json`, `m5-runtime.log`,
`m5-persistence.log`, `m5-native-tests.log` e `m5-scene.bmp`. Os contadores
`vm_peak` nos logs medem bancos/snapshots do runtime e não o consumo físico
total de Linux, host e GPU.

Resultado local: 45 verificações da sessão em dois boots e 15 grupos nativos
aprovados, além da regressão M4 e dos componentes PtyShell, ProcessGroups,
UnixSockets, ChildExec e MuslLoader. Debug e Release x64 compilaram com saída
zero; os hashes dos 37 arquivos gráficos, do BusyBox e da musl correspondem
nos dois layouts. O relatório reunido é `validation/m5-final-validation.json`.
O teste MuslLoader foi repetido após corrigir a seleção do executável Python
no builder compartilhado para usar explicitamente o MSYS2.

Os testes são de componentes no PC. AppContainer e Xbox continuam sem execução
nesta etapa; aceitação no console, suspensão/retomada, orçamento global,
rede externa e áudio permanecem como trabalho posterior. M5 não estabelece
um desktop completo de distribuição nem compatibilidade com binários não preparados.
