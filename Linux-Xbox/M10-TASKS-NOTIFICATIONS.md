# M10 — capacidade do executor, inotify e signalfd

O executor cooperativo existente foi ampliado de 8 para **64 tarefas simultâneas**, contando processos e threads no mesmo limite. As tarefas continuam alocadas sob demanda. O limite compartilhado também dimensiona as tabelas de sinais, deduplicação de VMs e retenção de bancos de memória; a alteração não se resume ao vetor principal.

A admissão de um novo fork privado verifica um orçamento de **512 MiB de snapshots**, contando cada VM compartilhada uma vez, e devolve EAGAIN antes de copiar uma VM que excederia esse orçamento. Pthreads continuam compartilhando a VM. Esse orçamento limita a admissão das cópias de fork; não representa um limite global de toda a memória do app, nem preempção ou paralelismo SMP. O limite de descritores por tabela continua em 64.

## Notificações de arquivos

`CONFIG_INOTIFY_USER=y` e `CONFIG_FSNOTIFY=y` habilitam a implementação real do LKL. O backend traduz as chamadas x86-64 `inotify_init`, `inotify_init1`, `inotify_add_watch` e `inotify_rm_watch` para o kernel, usando o contexto de diretório e a tabela de descritores existentes.

Leitura, bloqueio cooperativo, poll/epoll, dup, fork, exec, CLOEXEC, FIONREAD, remoção e eventos/cookies de rename reutilizam os mecanismos existentes. Os eventos são gerados por operações no VFS Linux, incluindo operações dos processos filhos. Não se trata de um observador paralelo do sistema de arquivos Windows.

## Notificações de sinais

`CONFIG_SIGNALFD=y` está habilitado. Para os programas Linux nativos, `signalfd`/`signalfd4` usam o estado de sinais do runtime: os PIDs e as filas desses programas são distintos da tarefa host interna do LKL.

Cada descrição de arquivo mantém a máscara e usa eventfd do LKL somente para transportar prontidão ao poll/epoll existentes. A leitura retorna registros Linux de **128 bytes**, preenchidos com sinal, remetente, UID, código e status de SIGCHLD; consome os bits das filas existentes sem criar uma segunda fila de sinais. A coalescência dos sinais padrão preserva os metadados do primeiro remetente pendente.

Há suporte a NONBLOCK, CLOEXEC, atualização de máscara, descrições compartilhadas por dup/fork/threads, read/readv, leitura bloqueante cooperativa, ausência de prontidão para escrita, consumo de sinais e validação de ponteiros antes do consumo. SIGKILL e SIGSTOP são retirados da máscara. Os caminhos de espera retêm a identidade da descrição por meio dos pins existentes.

O contrato abrange os sinais e ações já suportados pelo runtime, incluindo kill/tkill/tgkill e SIGCHLD. Esta etapa não amplia as filas de sinais realtime, sigqueue, altstack ou outras ações de sinais ainda limitadas no executor. O eventfd não expõe seu contador como conteúdo de signalfd.

Os logs de callback e arquivo passam a identificar `task_limit=64`, orçamento de fork e criação de descritores inotify/signalfd.

## Build e validação sem instalação

```powershell
pwsh -NoProfile -File MoCoLinux/src/colinux/os/uwp/kernel/Prepare-LklKernel.ps1
pwsh -NoProfile -File Linux-Xbox/tools/Test-LinuxNotifications.ps1
pwsh -NoProfile -File Linux-Xbox/tools/Test-M95Recovery.ps1 -NoBuild
pwsh -NoProfile -File Linux-Xbox/tools/Test-M8Preparation.ps1 -NoBuild
pwsh -NoProfile -File Linux-Xbox/tools/Build-XboxAcceptancePackage.ps1 -Milestone M10
```

A preparação reutiliza fontes locais com revisão correspondente ao pin e os arquivos necessários presentes. O download e a conferência do arquivo-fonte completo continuam necessários quando o cache precisa ser criado ou complementado. Isso evita exigir novo download de um kernel já preparado.

`Test-LinuxNotifications.ps1` usa imagens descartáveis e executa dez cenários com TLS por software:

- signalfd: ABI, ordenação/coalescência, remetente, máscara, dup, epoll ET, readv, escrita rejeitada, argumentos inválidos e EFAULT sem consumo;
- signalfd entre processos: descrição herdada, pendências por processo, bloqueio/despertar, SIGCHLD e waitpid;
- signalfd entre pthreads: sinal direcionado e despertar cooperativo;
- inotify: create/modify/close/rename/delete, cookies, dup, epoll, FIONREAD, remoção de watch e EFAULT;
- inotify com filho: watch herdado, leitura bloqueante e IN_ONESHOT;
- exec nativo: preservação de pendências e descrições, chamadas legadas e CLOEXEC;
- 16 processos filhos simultâneos, em três rodadas, com isolamento e liberação de slots;
- pthreads: 63 workers simultâneos, EAGAIN na tentativa seguinte, recuperação dos slots, 128 create/join e regressões de TLS/futex/sinais;
- regressão de epoll;
- regressão de sinais entre processos.

Os componentes nativos verificam os limites do orçamento, overflow e coalescência dos metadados de sinais. As imagens são verificadas em cópias por fsck, rejeitando reparos. Testes não alteram discos de sessões do usuário e não registram pacote ou certificado.

Evidências principais: `validation/m10-all-validation.json`, `validation/m10-components.log`, `validation/m10-summary.json` e `AppPackages/M10/signature-validation.json`. O pacote Debug x64 contém o LKL recompilado e as dependências de runtime; não depende de outro pacote framework. A execução dos novos componentes no Xbox requer coleta posterior e não é estabelecida pelos testes CLI no PC.
