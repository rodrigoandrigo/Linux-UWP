# M3 — loader musl, TLS dinâmico e módulos perfilados

A etapa agora executa o loader real da musl 1.2.6, com TLS/DTV dinâmico,
`dlopen`, `dlsym`, `dlclose`, construtores e finalizadores. O linker eager da
primeira entrega permanece disponível para `/lib/ld-moco-x86_64.so.1`.

## Integração

- Os layouts Debug/Release incluem a musl, perfil e licenças. O bootstrap
  do aplicativo popula `/lib/ld-musl-x86_64.so.1`, seu perfil e os aliases de
  libc em cada boot; o diagnóstico script-musl valida esse mesmo caminho.
- O caminho PT_INTERP `/lib/ld-musl-x86_64.so.1` carrega o ELF da musl e seu
  perfil `.moco` pelo VFS. O host materializa programa e interpretador sem fazer
  suas relocações e entra em `_dlstart`. AT_BASE aponta para a musl; AT_ENTRY,
  AT_PHDR e AT_PHNUM descrevem o programa original. AT_EXECFN fornece a origem
  do executável. A chamada direta ao interpretador também é suportada.
- A musl original mantém a busca de dependências, resolução de símbolos,
  relocações, TLS estático/dinâmico, DTV, locks e API dlfcn. Não há um segundo
  gerenciador de TLS, tabelas de módulos ou escalonador implementando essas APIs.
- A adaptação de `map_library` solicita o mapeamento nativo perfilado por uma
  chamada privada do port. O host lê o fd real com I/O posicional, preserva sua
  posição e exige o `.moco` correspondente. O módulo mantém um anchor do fd
  reutilizando UserMappedFile, para preservar o inode após close/unlink e evitar
  reutilização da identidade durante dlopen de um arquivo recriado. O perfil mantém o contrato anterior:
  tamanho/digest do ELF e sites explícitos de syscall; não autentica código.
- Os módulos usam `NativeMappings`/`NativeRegion` e o pool existente de bancos.
  RX é selado depois da escrita e dos patches de syscall. Cada região recebe
  seu registro Windows de exceções; sites, recuperação de FS e handlers de
  sinais também reconhecem os módulos ativos. Snapshots preservam layout,
  proteções, dados privados e metadados de registro durante fork/trocas de VM.
- GNU_RELRO de programa, interpretador e DSOs usa as proteções existentes.
  Escritas em código executável e W+X continuam proibidas. Não se habilitou mmap
  executável arbitrário: a entrada executável exige o caminho ELF perfilado.
- Para atualizar DTV de threads existentes, a musl reutiliza sua lista de
  pthreads e seus locks. As operações QUERY, REGISTER_PRIVATE_EXPEDITED e
  PRIVATE_EXPEDITED de membarrier usam uma barreira do host no modelo cooperativo
  existente, com registro compartilhado pelo grupo. Não se afirma suporte SMP.
- A origem de executáveis usa AT_EXECFN em vez de `/proc/self/exe`, pois este
  VFS não monta procfs. A origem permanece lexical, conforme o port anterior.

## Semântica de dlclose

`dlclose` preserva a semântica da própria musl: valida o handle, mas não descarrega
uma biblioteca carregada com sucesso. Abrir/fechar o mesmo conjunto de bibliotecas
reutiliza os módulos; seus construtores executam uma vez e os finalizadores
executam na saída normal. Exec/encerramento liberam os bancos quando nenhuma VM
os referencia. Bibliotecas carregadas parcialmente por um dlopen que falha são
removidas pelo rollback da musl, incluindo suas regiões e registros nativos.

Referência: [semântica de descarregamento da musl](https://wiki.musl-libc.org/functional-differences-from-glibc.html#Unloading_libraries).

## Build reproduzível, sem instalar pacote

```powershell
./Linux-Xbox/tools/Build-LinuxMuslShared.ps1
./Linux-Xbox/tools/Build-LinuxMuslProgram.ps1 -NoBuildLibc
./Linux-Xbox/tools/Test-LinuxMuslLoader.ps1 -CliOnly
./Linux-Xbox/tools/Test-LinuxCliComponents.ps1
./Linux-Xbox/tools/Test-NativeHost.cmd
```

`Build-LinuxMuslShared.ps1` reutiliza o arquivo/pin musl 1.2.6 e as adaptações de
syscall e pthreads de M1. O loader recebe apenas as adaptações de mapeamento e
origem, em `prepare_musl_loader.py`. Os outputs ficam em
`MoCoLinux/.native-kernel/musl-shared`, sem instalar certificado ou pacote UWP.
O link exige ausência de símbolos indefinidos. Três auxiliares de aritmética
complexa do compiler-rt 19.1.7 são compilados para a ABI Linux; fontes/licença
possuem checksums em `compiler-rt.lock.json` e são baixados do LLVM oficial.
Não há dependência de caminhos de outros projetos.

Programas usam o Scrt1 da musl, libc compartilhada, `main` normal e
PT_INTERP `/lib/ld-musl-x86_64.so.1`. Cada ELF/DSO ainda deve ser recompilado e
acompanhar seu perfil, mesmo quando contém zero syscalls. Sites são declarados
por símbolos no port; não se descobrem instruções por varredura de executáveis.
A imagem Linux de teste recebe os ELFs por staging em uma cópia descartável.
Isso não registra ou instala um aplicativo Windows.

## Validação

`Test-LinuxMuslLoader.ps1 -CliOnly` executa três casos independentes com watchdog:
startup via PT_INTERP, teste completo e chamada direta do interpretador. Confere:

- TLS do executável e de DT_NEEDED, incluindo acesso em construtor;
- dlopen após criar duas pthreads: DTV e TLS de ambas atualizados pela musl;
- thread criada depois de dlopen, template inicial e alinhamento TLS de 64 bytes;
- isolamento de TLS entre threads e depois de fork;
- escopos RTLD_LOCAL/RTLD_GLOBAL, dlsym, dlerror, dladdr e dl_iterate_phdr;
- 24 ciclos de dlopen/dlclose reutilizando handle e construtor único;
- falhas por arquivo ausente, símbolo forte ausente, perfil incompatível e 96
  rollbacks de carga com TLS, recuperação posterior e recriação de arquivo,
  preservando os módulos já funcionais;
- syscall perfilada dentro da DSO, recuperação de FS perdida dentro do módulo e
  falha real de escrita em GNU_RELRO tratada pelo registro nativo de exceções;
- finalizadores na saída, sync/unmount/flush sem erro e fsck sem reparação.

O teste legado `Test-LinuxDynamicElf.ps1` mantém os cenários do linker eager,
PIE/ET_EXEC e seus 11 casos de validação. O agregador passa a ter 26 componentes.
Logs: `validation/linux-musl-loader-*.log`, `validation/m3-musl-*.log` e
`validation/cli-components/results.json`. Consolidação:
`validation/m3-musl-summary.json`. Os comandos de builds Debug/Release x64 estão
em [BUILDING.md](BUILDING.md), com geração de pacote e assinatura desabilitadas.

## Limites mantidos

- É a musl portada, com syscalls e módulos perfilados; não se promete executar
  binários arbitrários ou glibc de uma distribuição. O conjunto de syscalls do
  projeto continua limitado. Esta etapa não integra compositor, rootfs de
  distribuição, rede externa ou áudio.
- Pthread joinable e escalonamento cooperativo, oito tarefas, sem SMP/preempção
  geral. Continuam as restrições de M1 para detach e fork/exec multithread.
  Pilhas de thread em arquivos ou módulos descarregáveis são rejeitadas.
- Cada ELF tem até 16 MiB e 128 sites. A imagem inicial continua limitada ao
  pool de imagem existente; módulos de runtime compartilham o pool de mapas de
  64 MiB/256 extents com heap/stacks anônimos. Cada região de módulo reserva
  mais 64 KiB para metadados nativos. Não é um orçamento total do aplicativo.
- Aceita PT_LOAD legível sem W+X, sem sobreposição de páginas, com alinhamento
  de até 64 KiB. O host valida limites/segmentos/perfis; a musl interpreta suas
  tabelas de relocação. O runtime continua sendo para código confiável, sem
  isolamento entre processos Windows. Não foi acrescentado ASLR.
- A musl mantém suas próprias diferenças de ABI, como retenção em dlclose e
  comportamento de resolução dinâmica. Não se trata de paridade com glibc.
- Scripts no host Windows e builds UWP não estabelecem execução em AppContainer
  ou no hardware Xbox. Nenhum pacote ou certificado foi instalado.


