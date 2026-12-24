# M1 — threads Linux com VM compartilhada

Implementação em 23/12/2026. Modelo: threads Linux joinable, cooperativas,
executadas por um único worker Windows. Os testes são de componentes no PC;
não foi instalado nem registrado pacote UWP ou certificado.

## Comportamento implementado

- `pthread_create` e `pthread_join` reais da musl 1.2.6 portada, com resultado
  de retorno, destrutores de TLS e reutilização dos slots.
- Threads compartilham um `NativeVm`: imagem executável, dados/globais,
  heap, mapeamentos privados/anônimos e a memória da pilha inicial. `fork`
  continua criando um snapshot independente.
- Cada thread conserva seu contexto, RSP/pilha, FS/TLS, máscara de sinais,
  clear-TID e espera de I/O/futex. `getpid` retorna o TGID; `gettid` retorna
  o identificador da thread.
- A criação usa `KernelSyscalls::CloneForFork` e seus objetos de arquivos/cwd.
  As disposições de sinais e a fila de sinais pendentes de processo são
  compartilhadas; sinais direcionados e máscaras continuam por thread.
- Futex privado usa identidade da VM; futex anônimo compartilhado conserva a
  identidade do backing entre processos. WAIT/WAKE e deadlines existentes são
  reutilizados. REQUEUE e CMP_REQUEUE foram acrescentados às mesmas filas para
  as condições da musl, com wake antes da transferência e erro de comparação
  sem alteração das filas.
- Saída de thread limpa clear-TID e acorda joiners. A thread inicial pode
  terminar deixando as demais vivas. `exit_group` e sinais fatais encerram o
  grupo; pthreads não produzem notificações de filho para `waitpid`/SIGCHLD.

## Pilhas e ABI

A pilha Linux inicial agora é uma região comprometida separada da pilha do
escalonador Windows, com página de guarda. As novas pilhas são os mapeamentos
fornecidos pela musl ou pelo chamador. Assim, outra thread pode acessar uma
variável viva na pilha da thread inicial sem atingir frames do host.

O trampoline mantém StackBase/StackLimit do NT_TIB coerentes com a pilha ativa
durante execução e despacho de exceções, e restaura os limites Windows antes de
retornar ao escalonador. Cada retorno verifica essa restauração. A base GS do
Windows é preservada; o FS do Linux continua específico da thread e o FS do
host é restaurado nas transições.

Na musl, `clone.s` passa a ter dois pontos de syscall declarados por símbolo:
`moco_clone_site` e `moco_clone_exit_site`. A troca de RSP do filho precisa da
semântica de syscall nesse ponto; um `call` para o gate comum acrescentaria um
retorno na pilha errada. Os sites são incluídos pelo gerador `.moco` existente,
com suas verificações de imagem e instrução. Programas que usarem pthreads
devem ser recompilados com essa musl.

## Validação reproduzível sem instalação

Da raiz `Linux-UWP`, em PowerShell 7:

```powershell
& ./Linux-Xbox/tools/Test-LinuxThreads.ps1 -CliOnly
& ./Linux-Xbox/tools/Test-LinuxCliComponents.ps1
```

O teste de threads prepara a musl no cache local, compila o host e um ELF C,
e usa uma cópia descartável da imagem Linux. Cada execução tem watchdog,
logs separados e verificações de status, unmount, sync e flush. O agregador
contém os 22 componentes anteriores e o novo componente Threads.

O programa `thread_test.c` cobre:

1. Globais, heap, variável na pilha do pai, mmap privado, proteção de páginas,
   criação de novo mapeamento, descritores/offsets e cwd comuns.
2. TGID/TID, TLS/errno distintos, mutex, condição, timed wait e sinal direcionado.
3. 128 ciclos create/join, retorno do filho e destrutores TLS.
4. REQUEUE/CMP_REQUEUE, comparação inválida, contagens inválidas e wake no destino.
5. Oito tarefas totais, erro na criação excedente, rollback e recuperação; rejeição
   de flags/pilha inválidos e de fork/exec multithread nesta etapa.
6. Ausência de SIGCHLD para pthreads e fork/wait normal depois dos joins.
7. Saída da thread inicial, `exit_group`, guarda em pilha personalizada e SIGTERM
   do grupo, em execuções separadas.
8. Sinal de processo bloqueado em todas as threads, entregue à thread que o
   desbloqueia, com consumo da pendência compartilhada.

Evidência consolidada: `validation/m1-summary.json` e
`validation/m1-summary.txt`. Logs por caso: `validation/linux-threads-*.log`.
Os logs de build são `validation/m1-build-*-final.log`.

### Contadores de memória

`vm_copy_bytes` registra o volume lógico dos bancos capturados em snapshots,
incluindo imagem, mapas e pilha inicial viva. `vm_peak_snapshot_bytes` é o pico
de armazenamento desses snapshots, contando cada VM compartilhada uma vez.
Esses contadores não são o working set total e não incluem todas as cópias
internas do Windows nem o custo de renderização.

O script também amostra o pico de working set e os bytes privados do processo
de diagnóstico a cada 20 ms. Os valores são identificados como `sampled_peak_*`;
amostragem pode perder um pico muito curto. Eles descrevem o processo Windows
com LKL no PC, sem estabelecer o orçamento disponível no Xbox.

## Limites explícitos de M1

- Escalonamento cooperativo e oito tarefas totais. Não há paralelismo host/SMP
  nem preempção geral de laços de CPU sem pontos de troca.
- O caminho implementado é joinable. A musl portada retorna ENOTSUP para
  criação detached e `pthread_detach`; munmap sobre a pilha ativa é rejeitado.
  Auto-unmap de pilha e detach exigem uma etapa posterior.
- `fork`/`exec` em grupo multithread e a substituição de imagem por thread que
  não é líder retornam erro explícito. `fork` após os joins foi preservado.
- CLONE_VM sem CLONE_THREAD, cancelamento completo de pthreads, sinais realtime,
  altstack e outras extensões não passam a ser suportados por esta entrega.
- mmap por arquivo foi acrescentado em [M2](M2-FILE-MAPPINGS.md). ELF dinâmico, compositor, rede externa e áudio continuam
  sendo os marcos seguintes do plano de desktop.
- Não há validação em AppContainer ou hardware Xbox nesta tarefa. Debug e
  Release x64 são verificações de compilação e linkagem.

