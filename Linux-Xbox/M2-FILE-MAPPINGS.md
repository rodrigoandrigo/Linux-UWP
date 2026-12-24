# M2 — mapeamentos por arquivo e memória compartilhada

M2 estende `NativeMappings`, os bancos de VM, o escalonador e os futex existentes.
Não acrescenta outro escalonador nem outra tabela de descritores Linux.

## Comportamento implementado

- `mmap` de arquivo regular com `MAP_SHARED` ou `MAP_PRIVATE`, offsets de 4 KiB,
  permissões, `mprotect`, `munmap` parcial e `msync`. Escritas privadas não são
  persistidas. `MAP_FIXED_NOREPLACE` preserva o mapeamento existente.
- Aliases compartilhados usam views da mesma seção Windows: uma escrita fica
  imediatamente visível em outro endereço, inclusive na mesma fatia de CPU.
  Arquivos são identificados por dispositivo/inode do VFS LKL. Uma descrição
  independente mantém o inode vivo sem alterar posição ou `O_APPEND` do fd do
  programa; fechar ou remover o arquivo não invalida o mapa.
- O backing compartilha a vida útil dos mapas/bancos de processos. `fork` herda
  compartilhamento; mapas privados continuam nos snapshots privados da VM.
  Threads M1 usam a mesma VM. Futex compartilhado considera identidade do backing
  e offset absoluto, permitindo esperar/acordar por aliases distintos.
- Escritas compartilhadas são publicadas no VFS nos limites de syscall/troca de
  banco; operações de escrita/truncamento recarregam o backing. `pread`/`pwrite`
  não alteram o offset do descritor. `msync` também chama o fsync do LKL.
- Truncamento remove acesso a páginas inteiras além do EOF, traduzindo a falha
  em `SIGBUS`; crescimento disponibiliza páginas zeradas. A cauda da última
  página pode ser acessada, mas bytes além do tamanho não aumentam o arquivo.
- `memfd_create` com `MFD_CLOEXEC`, `dup` e transferência `SCM_RIGHTS` reutilizam
  descritores reais do LKL. `shm_open`/`shm_unlink` da musl usam `/dev/shm`,
  montado pelo kernel como tmpfs (ramfs no LKL sem MMU), modo 1777.
- O preparo do kernel habilita `MEMFD_CREATE` e corrige o caso de arquivo vazio
  do tiny-shmem: tamanho zero não exige alocação de páginas contíguas.

## Validação sem instalação

```powershell
./Linux-Xbox/tools/Test-LinuxFileMappings.ps1 -CliOnly
./Linux-Xbox/tools/Test-LinuxCliComponents.ps1
./Linux-Xbox/tools/Test-NativeHost.cmd
```

O teste M2 compila um ELF com a musl portada, usa uma cópia descartável da imagem
Linux e exige encerramento com sync/unmount/flush sem erro. Casos: aliases,
permissões, isolamento privado, offsets/O_APPEND, persistência após reiniciar o
kernel, EOF/truncamento, 80 ciclos de remoção/recriação, memfd, POSIX shm,
fork/pthreads/futex, passagem de fd por socket Unix e SIGBUS na tarefa inicial.
Cada execução tem watchdog.
Logs: `validation/linux-file-mappings-*.log`; consolidação: `validation/m2-summary.json`.

## Limites desta etapa

- Até 64 MiB de capacidade comprometida para o conjunto de backings por arquivo;
  cada arquivo/intervalo também está limitado a 64 MiB. A reserva de cada seção
  é virtual; a capacidade comprometida cresce e é liberada com a última referência.
  O pool existente de mapas continua limitado a 64 MiB/256 extents. Isso não é
  um orçamento total de memória do aplicativo.
- `MAP_PRIVATE` usa cópia antecipada. `MS_ASYNC` faz a mesma publicação síncrona;
  não há fila separada de writeback. Erros de I/O são propagados.
- `MAP_FIXED`, mapas executáveis e execução de bibliotecas dinâmicas permanecem
  para M3. NOREPLACE exige endereço compatível com a granularidade de reserva
  Windows de 64 KiB (com o prefixo do offset para views compartilhadas).
- O ramfs sem MMU ainda aplica seu limite de alocação contígua ao primeiro
  ftruncate de um arquivo vazio (4 MiB nesta configuração); isso também afeta
  memfd/POSIX shm. O limite de 64 MiB do backing não remove limites do VFS.
- M4 acrescenta `MFD_ALLOW_SEALING`, `F_SEAL_SHRINK` e `F_SEAL_SEAL` no frontend,
  compartilhados por dup/fork/SCM_RIGHTS. Demais seals retornam `EOPNOTSUPP`.
  Não há SysV shm, huge pages ou persistência de `/dev/shm` entre boots.
- Pilhas de pthreads em mapas por arquivo são rejeitadas: truncar uma pilha ativa
  invalidaria também o tratamento de exceções do host. Use as pilhas anônimas M1.
- Mantêm-se os limites cooperativos de M1. O resultado dos scripts é validação
  no host Windows, sem execução em AppContainer ou hardware Xbox.

Próxima etapa: M3, carregamento ELF dinâmico e módulos perfilados, antes de
integrar bibliotecas e um compositor real ao runtime.

