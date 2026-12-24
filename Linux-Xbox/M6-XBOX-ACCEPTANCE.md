# M6 — preparação de validação e aceitação no Xbox

Esta entrega prepara o pacote e os mecanismos de medição. **Nenhum pacote ou
certificado foi instalado, e nenhum teste foi executado em Xbox nesta etapa.**
Os resultados locais são de scripts, componentes nativos, WARP e fixtures HTTP
em loopback. O relatório do aplicativo distingue aprovação funcional em Xbox
de aceitação final; os critérios manuais permanecem pendentes.

## Pacote Debug x64 autocontido

```powershell
./Linux-Xbox/tools/Build-XboxAcceptancePackage.ps1
./Linux-Xbox/tools/Test-M6Preparation.ps1
```

O builder compila Debug x64, reaproveita o MSIX não assinado produzido pelo
MSBuild, incorpora os runtimes locais, audita o fechamento das dependências e
gera o pacote assinado em:

`AppPackages/M6/Linux-Xbox_M6_1.0.0.0_x64_Debug.msix`

O pacote inclui kernel LKL ligado ao executável, BusyBox, loader musl,
compositor, aplicativos, serviços, bibliotecas ELF, perfis, assets, imagem
semente e licenças. Inclui também as seis DLLs C++ de que o executável depende:
`concrt140d_app`, `msvcp140d_app`, `vccorlib140d_app`, `vcruntime140d_app`,
`vcruntime140_1d_app` e `ucrtbased`. Não há PackageDependency em VCLibs ou em
outro framework externo. As APIs de Windows/UWP/Direct3D são fornecidas pelo
sistema operacional e não são copiadas de System32.

O auditor verifica arquitetura x64, imports normais e atrasados, exports dos
provedores locais, dependências ELF e hashes dos 15 perfis `.moco`. O verificador
confere os blocos do payload, a assinatura CMS, a identidade do publisher e os
digests assinados do blockmap/content types. Material privado de assinatura é
rejeitado dentro do payload. O pacote é de desenvolvimento Debug, não uma
submissão à Store nem uma certificação de compatibilidade no console.

A assinatura usa o PFX de desenvolvimento já existente, correspondente ao
publisher `CN=rodri`. Somente o certificado público `.cer` acompanha o MSIX.
Nenhum certificado é importado no PC ou no console; a verificação usa confiança
customizada em memória. A política de confiança de um Xbox futuro deverá
aceitar esse certificado para uma instalação autorizada separadamente.

Artefatos de auditoria ao lado do pacote: `package-audit.json`,
`dependency-closure.json` e `signature-validation.json`.

## Logs no console

`App::App` inicializa o logger com
`ApplicationData::Current->LocalFolder->Path + "\\linux-runtime.jsonl"`.
O mesmo registro é enviado ao callback C++ configurado por
`diagnostics::SetCallback` e ao arquivo. O callback da aplicação alimenta uma
fila limitada, consumida pelo painel do teste M6; o callback não acessa XAML
diretamente pelo thread do kernel.

As origens incluem `kernel`, `guest`, `app`, `resources`, `preflight`,
`presentation`, `acceptance`, `lifecycle` e `exception`. Cada registro JSONL
contém sequência, relógio monotônico, ID da solicitação, origem e mensagem.
Bytes não ASCII são escapados individualmente; o registro preserva os bytes
da origem, sem depender da codificação do console Windows. Callbacks concorrentes
podem ser ordenados pelo número de sequência. Callbacks são executados fora
dos mutexes do dispositivo/logger e reentrada não causa deadlock.

O arquivo é limitado a 4 MiB e reinicia ao atingir o limite. A fila do callback
é limitada a 16 KiB. Estatísticas de erros de escrita/callback e contagem de
entregas são incorporadas ao relatório. Suspensão, mudança do limite de memória,
exceção WinRT e panic do kernel provocam flush. Os logs não dependem de debugger,
stdout ou OutputDebugString no Xbox. Os arquivos de diagnóstico anteriores
continuam disponíveis em LocalFolder.

## Fluxo funcional no aplicativo

O botão **Validar Xbox M6** ou a ativação `xbox-acceptance` executa a fase
inicial. `xbox-acceptance-persistence`, em um novo processo, executa a segunda
fase sobre a mesma imagem isolada. A opção automatizada usa uma solicitação
one-shot em LocalFolder:

```text
MOCO_XBOX_ACCEPTANCE_V1
id-ASCII-unico
initial
```

O nome é `linux-xbox-acceptance.txt`; a segunda fase usa `persistence`. Somente
essas duas fases são aceitas, o ID é validado e a solicitação é consumida uma
vez. Não é uma interface de execução arbitrária de comandos.

O teste reutiliza `DesktopProbe` da M5, agora com dispositivos fornecidos pelo
chamador e callback de captura. O mesmo driver atende CLI e UWP. Ele mede:

- Família do dispositivo, disponibilidade de FSGSBASE, execução nativa real e
  probes existentes de bancos de memória/imagem antes do boot LKL.
- Uso e limite real de memória, amostras periódicas e eventos de mudança.
- Dois boots em processos distintos: três aplicativos reais, preferências,
  edição, recuperação, PTY/BusyBox, restart do serviço e persistência.
- Captura do framebuffer e readback do backbuffer Direct3D pelo mecanismo
  `ExportRenderedFrame` existente, enquanto a cena está visível no compositor.
  Três amostras do GPU são comparadas com o quadro Linux, considerando escala.
- Encerramento/coleta dos processos, halt, sync, flush e unmount.
- Escrita do log e entrega efetiva pelo callback.

Os arquivos ficam em LocalFolder: `m6-acceptance.json`, `linux-runtime.jsonl`,
`m6-gpu.bmp`, `m6-framebuffer.bgra` e `linux-home-acceptance.img`. A fase inicial
substitui apenas essa imagem de aceitação. O disco normal `linux-home.img` não
é alterado. Uma fase de persistência sem imagem anterior falha.

`functionalPassed` exige os testes funcionais, GPU, logs saudáveis, orçamento
de memória e ausência de transição de suspensão/retomada durante o ensaio.
`hardwareFunctionalPassed` exige adicionalmente `deviceFamily=Windows.Xbox`.
`acceptanceComplete` permanece **false**, com os critérios manuais pendentes.
Os contadores de snapshots do runtime não são confundidos com memória física
total do aplicativo.

## Device Portal, em uma etapa futura autorizada

O transporte existente ganhou `-Scenario M6`:

```powershell
./Linux-Xbox/tools/Test-XboxLinux.ps1 -Scenario M6 `
    -PortalUri https://ENDERECO:11443/ -Credential $cred
```

Esse script pressupõe o pacote já disponível no console. Não instala, atualiza
ou desinstala pacotes e não importa certificados. Reutiliza os endpoints WDP,
autenticação, CSRF, checagem de família e identificação de processo existentes.
Faz duas solicitações/ativações, baixa relatórios, logs e capturas, e encerra
somente o processo identificado depois de comprovar resultado fresco e limpo.
Relatório obsoleto, família incorreta, falha ou mudança de proprietário impede
o encerramento automático. Os dados e logs baixados são correlacionados por
ID e fase. Sem alvo fornecido nesta tarefa, apenas o fixture em loopback foi usado.

## Matriz de aceitação manual pendente

| Critério | Evidência exigida no console |
| --- | --- |
| Suspender/retomar | Arquivos salvos íntegros, logs dos eventos, apresentação e entrada retomadas; testar separadamente do ensaio funcional. |
| Pressão de memória | Limites/uso observados na categoria real do app, eventos de mudança, comportamento ao entrar em background e encerramento seguro. Não há aumento artificial do limite. |
| Ensaio prolongado | Manter sessão e repetir abertura/fechamento/edição; medir memória, CPU, latência, logs limitados e persistência. |
| Entrada física | Conferir teclado, ponteiro, foco, perda de foco, resize e navegação. A sessão ainda não implementa um mouse virtual por gamepad. |

Esses itens precisam de execução real e de evidências próprias antes de aceitar
o desktop no Xbox. Rede Linux externa, áudio, ABI geral de distribuição e os
limites documentados de M1–M5 continuam fora da comprovação desta preparação.

## Evidências locais

`Test-M6Preparation.ps1` reúne teste concorrente de callback/arquivo/rotação,
45 verificações desktop em dois boots, grupos nativos com WARP, 16 casos de
relatório, quatro cenários mock M6, nove cenários mock legados e cinco casos
negativos de payload. Relatórios: `validation/m6-preparation-summary.json`,
`m6-runtime.jsonl`, `m6-log-tests.log`, `m6-acceptance-transport.log` e os
relatórios de assinatura/payload ao lado do MSIX.

Referências: [MakeAppx](https://learn.microsoft.com/en-us/windows/uwp/packaging/create-app-package-with-makeappx-tool),
[assinatura de pacote com SignTool](https://learn.microsoft.com/en-us/windows/uwp/packaging/sign-app-package-using-signtool),
[MemoryManager](https://learn.microsoft.com/en-us/uwp/api/windows.system.memorymanager),
[memória e ciclo de vida UWP](https://learn.microsoft.com/en-us/windows/uwp/launch-resume/reduce-memory-usage).
