# Após M6: evidências do Xbox e próxima implementação

Análise dos seis arquivos fornecidos em Downloads. Eles são dados de diagnóstico,
não instruções de execução. Não houve instalação nem execução remota nesta revisão.

## O que os arquivos comprovam

- `native-smoke.log`: bancos de memória/imagem PASS; ELF executado, status=0,
  exit=37 e fault=0. Isso comprova esse teste nativo, não TLS musl ou um desktop.
- `kernel-boot.log` e `kernel-live.log`: boot LKL, uname/VFS e ELF de teste
  passaram; o diagnóstico encerrou com halt=0. São testes independentes e sem
  correlação de nonce com a tentativa M6; não se deve tratá-los como uma sessão M5.
- `m6-acceptance.json`: Windows.Xbox, limite informado de 5 GiB, uso de cerca de
  65 MB. `fsgsbase=false` bloqueou o preflight antes do smoke e do kernel nesse
  fluxo. `kernelStatus=-38`, halt=-1, snapshots=0 e gpuPassed=false não provam
  uma falha posterior do compositor: essas fases não foram alcançadas.
- `linux-runtime.jsonl`: confirma esse bloqueio e mostra logs/callbacks sem erros.
  As amostras continuam após o relatório, com uso crescendo até cerca de 84 MB.
  Isso pede medição, mas não comprova vazamento ou falta de RAM.
- `linux-kernel-session.log` contém apenas o início de outro boot; sem conclusão
  ou identificação correlacionada, não permite atribuir causa a um travamento.

Os avisos de console inicial ausente e falta de proteção de memória pertencem
ao kernel mínimo/NOMMU já utilizado. O teste de boot passou apesar deles.

## Próxima etapa: M7 — capacidade efetiva de FS/TLS no Xbox

Prioridade: resolver a divergência entre o teste nativo aprovado e a barreira
baseada em `PF_RDWRFSGSBASE_AVAILABLE`, sem liberar às cegas instruções FS.

1. Separar no relatório “suportado”, “executado”, “aprovado” e “não executado”.
   O atual smokePassed=false também representa um teste pulado pelo gate.
2. Criar um probe controlado de capacidade efetiva, com tratamento de exceções,
   restauração garantida do estado Windows e resultado correlacionado. Comparar
   a informação do SO com o que o runtime realmente consegue executar.
3. Executar no Xbox a escada mínima: TLS estático musl, pthread_create/join com
   TLS isolado, loader musl/TLS dinâmico e dlopen/dlclose. Reusar M1/M3 e o logger.
4. Se FS não estiver disponível, definir a adaptação de acesso TLS do runtime
   confiável perfilado e rejeitar explicitamente os casos incompatíveis. Não
   considerar o smoke write/exit como validação de TLS.
5. Somente após essa escada, repetir M5/M6 no Xbox em dois processos, com
   compositor, três aplicativos, persistência, entrada e readback GPU.

Aceitação de M7: resultados reais e correlacionados desses testes no console,
nenhuma corrupção de FS/GS do host e nenhum falso PASS por fases não executadas.
Esta revisão apenas define M7; não altera a barreira de FS/TLS.

## O que ainda falta para o desktop completo

Além de M7 e da validação gráfica real, permanecem os limites de oito tarefas,
64 MiB internos do LKL, orçamento global host/kernel/GPU, suspensão/retomada,
pressão de memória e ensaio prolongado. M5 fornece aplicativos mínimos, não uma
distribuição: compatibilidade ampla de ABI/aplicativos, serviços padrão quando
necessários, rede Linux externa, áudio, internacionalização e interação por
controle precisam de etapas próprias. O limite de 5 GiB observado não remove
automaticamente os limites internos do port.

## Ajustes de interface nesta revisão

- Solicitação de escala desativada antes da inicialização XAML e uso de
  `UseCoreWindow` para evitar a margem TV-safe imposta pelo layout.
- SwapChainPanel ocupa o espaço disponível, sem Width/Height fixados pelo
  evento do contêiner. O framebuffer mantém 16:9, centralizado sem corte ou
  distorção, com o mesmo cálculo para renderização e coordenadas do ponteiro.
- Eventos GamepadB/GoBack e BackRequested são consumidos. O B não é convertido
  em Escape nem solicita saída da sessão. O B físico ainda precisa ser conferido
  no console; os testes locais não simulam a navegação de sistema do Xbox.

Referências: [entrada e botão B no UWP](https://learn.microsoft.com/en-us/windows/uwp/ui-input/gamepad-and-remote-interactions),
[UseCoreWindow](https://learn.microsoft.com/en-us/uwp/api/windows.ui.viewmanagement.applicationviewboundsmode).
