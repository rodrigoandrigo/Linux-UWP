# M7 — probe de FS/TLS, musl e pthreads

Atualização: [M7.1](M7.1-XBOX-PROBE.md) executa o probe protegido mesmo quando
CPUID/Windows não anunciam FSGSBASE e corrige a aceitação GPU e os applets do ash.

A implementação está disponível no botão **Validar M7: FS, musl e TLS** e na
ativação `xbox-m7`. A validação local usa o mesmo controlador do Xbox. Ela não
substitui a execução em hardware: `hardwarePassed` permanece falso no PC.

## Execução controlada

O probe consulta CPUID e registra `PF_RDWRFSGSBASE_AVAILABLE` apenas como
metadado. Uma thread descartável executa RDFSBASE, WRFSBASE e leitura de um
canário por FS em uma rotina assembly sem chamadas ao host. SEH trata apenas
exceções esperadas dentro dessa rotina. A saída normal e a saída por exceção
restauram FS; uma restauração impossível interrompe o processo. O ponteiro TEB
em GS também é comparado antes/depois. Não há opção para forçar suporte.

O runtime reutiliza esse teste efetivo, com cache por thread, para autorizar seus
mecanismos existentes de TLS, troca de contexto e recuperação de FS. Um indicador
negativo do Windows, sozinho, não bloqueia um probe efetivo aprovado. Se as
instruções falharem, os testes Linux ficam `not-run`; esta etapa não implementa
uma emulação alternativa das instruções FS.

O controlador carrega os ELF e perfis com `LoadHostExecPackage`, usa o staging
existente de `RunLinuxSession` e inicia uma única instância do LKL. A escada é:

1. Musl estático: TLS inicializado, BSS TLS e alinhamento de 64 bytes.
2. Duas pthreads simultâneas: create/join, retorno, isolamento de TLS e preservação
   da thread principal, usando o escalonador e os futex existentes.
3. Exec do PIE existente de teste M3, compilado com caminhos próprios M7:
   loader musl, construtores e TLS inicial de uma dependência.
4. TLS dinâmico/DTV para threads criadas antes e depois de dlopen, alinhamento,
   isolamento e 16 recuperações de FS dentro do módulo.
5. dlopen/dlsym/dlclose: escopos, retenção de módulos do musl, erros, rollback de
   perfil inválido e identidade do módulo após unlink/recriação. A mesma fixture
   M3 também verifica fork, proteção RELRO e destrutores.

## Artefatos no Xbox

O disco `linux-home-m7.img` é descartável e recriado do seed. Os discos de desktop
e de aceitação M6 não são usados. O app grava checkpoints em `m7-probe.json`,
substituindo o relatório anterior após flush do temporário, e envia logs pelo
callback existente e por `linux-runtime.jsonl`, ambos em
`ApplicationData::Current->LocalFolder`. Um nonce correlaciona os registros.

As fases usam `not-run`, `running`, `pass` e `fail`. O resultado global exige
saída limpa, sync/flush/unmount/halt, todos os marcadores e destrutores e as 16
recuperações. Um checkpoint com `complete=false` nunca é aceito. Interrupção do
ciclo de vida ou erro de entrega dos logs reprova a execução UWP.

O LKL só pode iniciar uma vez por processo. Execute M7 em um processo novo e
reinicie o aplicativo antes das execuções M6 inicial e de persistência. Se houver
travamento, preserve os checkpoints/logs e reinicie; os testes CLI encerram o
processo após 60 segundos. Não há cancelamento seguro do kernel dentro do app.

## Validação por scripts, sem instalação

```powershell
pwsh -File Linux-Xbox/tools/Build-M7Assets.ps1
pwsh -File Linux-Xbox/tools/Test-M7Probe.ps1
pwsh -File Linux-Xbox/tools/Build-XboxAcceptancePackage.ps1 -Milestone M7
```

`Test-M7Probe` executa o caso positivo e os negativos de perfil inválido antes
do boot e DT_NEEDED ausente após pthreads. Também rejeita evidência de PC como
aceitação Xbox e verifica a política de relatório com o indicador do SO negativo.
O teste nativo injeta UD2 antes da primeira instrução FS e após WRFSBASE, repetindo
16 vezes a restauração e um novo probe. Não altera o indicador real do sistema.

Para conferir um relatório coletado do console:

```powershell
pwsh -File Linux-Xbox/tools/Test-M7Report.ps1 -ReportPath C:/caminho/m7-probe.json -RequireXbox
```

O pacote Debug x64 fica em `AppPackages/M7`. A auditoria exige os cinco ELF M7,
perfis correspondentes e licença, verifica dependências ELF e imports/exports PE,
inclui os seis runtimes C++/CRT utilizados e exige zero dependências de framework
externas. APIs de plataforma continuam sendo fornecidas pelo sistema Xbox.
Assinatura SHA256, identidade do publisher, blockmap e conteúdo são verificados
sem registrar pacote nem importar certificado.

## Limite desta entrega

Os testes locais aprovados estão em `validation/m7-validation.json`,
`validation/m7-native-host.log`, `validation/m7-musl-regression.log` e
`validation/m7-desktop-regression.log`. A próxima evidência necessária é o
`m7-probe.json` real de um Xbox. Se FS efetivo reprovar, a próxima implementação
deve tratar a incompatibilidade de TLS; se aprovar, repetir M6 com compositor,
entrada, GPU e persistência. M7 não certifica um desktop Linux completo.
