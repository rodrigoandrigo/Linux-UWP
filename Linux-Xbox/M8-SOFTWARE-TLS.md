# M8 — backend TLS/FS por software

O runtime seleciona automaticamente `software` quando o probe efetivo de
FSGSBASE reprova, incluindo o caso observado no Xbox com `0xC000001D`.
Em hosts compatíveis, o caminho `native` continua disponível. Os resultados
reais de CPUID e do probe M7.1 permanecem registrados, mesmo quando o desktop
usa TLS por software.

## Integração

- O FS Linux virtual é o campo por tarefa já utilizado pelo escalonador.
  `arch_prctl(ARCH_SET_FS/ARCH_GET_FS)`, `CLONE_SETTLS`, fork, exec e restauração
  de tarefas usam esse valor. A implementação existente de pthreads e futex
  foi preservada.
- Os perfis ELF passam a declarar também endereços exatos de instruções FS,
  obtidos do disassembler LLVM durante o build. O cabeçalho `MOCOELF1` mantém
  o tamanho e o vínculo SHA256 com o ELF; o campo antes reservado identifica
  a versão 1 do perfil de instruções. O bit 63 de uma entrada marca um ponto
  FS, e os demais bits contêm seu endereço. Perfis antigos são rejeitados pelo
  backend por software e precisam ser regenerados.
- O loader valida e decodifica os pontos declarados. No backend por software,
  substitui o início da instrução por UD2, usando o mesmo mecanismo de exceções
  dos syscalls. O handler executa a operação com o FS virtual, valida o acesso
  pela memória existente e avança RIP pelo comprimento original.
- O loader musl e o mapeador de módulos preservam esses metadados no rebasing,
  nas imagens de exec/fork e nos módulos de dlopen. Os descritores decodificados
  acompanham os bancos de código já existentes.
- O backend suporta MOV, ADD, OR, AND, SUB, XOR, CMP e TEST escalares nas formas
  implementadas pelo decoder, com operandos de 8/16/32/64 bits, endereçamento
  ModRM/SIB/RIP, deslocamentos negativos e endereço de 32 bits. Também trata
  RDFSBASE/WRFSBASE perfilados e rejeita base não canônica sem alterar o contexto.
  LOCK em operações suportadas preserva a atomicidade entre as tarefas do
  único worker cooperativo existente. Os atomics/futex usuais seguem o caminho
  existente.
- Flags aritméticas e larguras de registradores são preservadas segundo cada
  operação. Acesso inválido produz a falha de memória Linux pelo handler
  existente. Instruções FS fora do conjunto suportado são rejeitadas com
  `-EOPNOTSUPP` antes da execução; não são interpretadas parcialmente.

O backend por software mantém os acessos TLS do guest independentes do FS físico
do Windows e não reescreve GS. O probe protegido continua medindo a capacidade
nativa. Em hosts que oferecem FSGSBASE, a preservação do estado FS do chamador
continua usando o mecanismo existente de salvamento/restauração.

## Relatórios e fixtures

`m7-probe.json` e `m6-acceptance.json` incluem `runtimeVersion: M8`,
`tlsBackend` e `softwareTlsInstructions`. `fsEffective` descreve a capacidade
nativa, portanto pode ser falso em uma execução aprovada pelo backend por
software. A aceitação exige operações TLS realmente emuladas e as demais fases
concluídas; remover a barreira de FS, sozinho, não aprova uma execução.

O teste M3/M7 reaproveitado distingue o ensaio de perda do FS físico, próprio
do caminho nativo, das leituras de TLS do módulo dinâmico pelo caminho por
software. `fsRepairs=0` é esperado nesse segundo caso. A sequência continua
verificando TLS inicial, pthread_create/join, isolamento, TLS dinâmico/DTV,
dlopen/dlclose, rollback, fork, RELRO e destrutores.

Logs mantêm os callbacks e o arquivo `linux-runtime.jsonl` em
`ApplicationData::Current->LocalFolder`. Os discos de diagnóstico continuam
isolados dos dados do desktop. Execute cada boot LKL em um processo novo.

## Validação reproduzível sem instalação

Os scripts M8 usam `Build-M8Profiles.ps1`, que reaproveita `Build-M7Assets.ps1`
e `New-ExecProfile.ps1` e atualiza o manifesto dos arquivos gráficos:

```powershell
pwsh -File Linux-Xbox/tools/Test-M8Preparation.ps1
pwsh -File Linux-Xbox/tools/Build-XboxAcceptancePackage.ps1 -Milestone M8
```

O primeiro script desabilita explicitamente o caminho nativo durante os testes,
sem modificar os resultados de CPUID/probe, e restaura as variáveis de ambiente.
Ele valida:

1. Decoder, larguras, endereçamento, falhas e 288 comparações de resultado/flags
   ADD/SUB contra operações nativas, além dos demais testes de componentes.
2. M7 completa pelo backend por software, com negativos de hash de perfil,
   instrução FS não suportada e dependência ausente no loader.
3. M6 inicial e persistência em processos separados, com o mesmo disco de teste,
   aplicativos, serviços, shell BusyBox, `cat`, preferências e logout.
4. Readback WARP 1200×900 pelo presenter/comparador compartilhado com UWP e
   comparação integral dos pixels do frame composto por libweston.

Os resultados ficam em `validation/m8-validation.json`,
`validation/m8-m7-software-validation.json`, `validation/m8-components-software.log`
e `validation/m8-m6-runtime*.jsonl`. Os relatórios distinguem a execução local
da aceitação física no Xbox.

O pacote `AppPackages/M8/Linux-Xbox_M8_1.0.0.0_x64_Debug.msix` inclui musl,
BusyBox, compositor, módulos, perfis FS atualizados e os runtimes C++/CRT
utilizados. A auditoria M8 exige perfis versão 1 para todos os ELF e zero
dependências externas de framework. Assinatura, blockmap, perfis e fechamento
de dependências são verificados sem instalar pacote ou certificado.

A execução desse backend no Xbox ainda deve ser confirmada com novos relatórios
M7/M6. O suporte de instruções FS está limitado ao decoder e aos programas
perfilados; novos programas podem exigir extensão do decoder e novos testes.
