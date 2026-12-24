# M9 — suspensão e retomada da sessão ativa

M9 conecta os hooks `OnSuspending`/`OnResuming` ao runtime da sessão. A sessão
desktop permanece em memória durante a suspensão; a retomada não inicia outro
kernel LKL no mesmo processo.

## Caminho de suspensão

1. O hook solicita um checkpoint com geração própria, bloqueia novos eventos
   de teclado/ponteiro e comandos de console, libera teclas/botões e interrompe
   a renderização pelos hooks existentes. Os comandos já enfileirados no console
   permanecem guardados.
2. Compositor, Files, Editor, Terminal e sessiond confirmam a geração. O editor
   grava o rascunho modificado pelo mecanismo existente de arquivo temporário,
   fsync e rename; sessiond sincroniza seu journal. A saída de um participante
   remove sua obrigação e confirmações de geração/PID antigos são rejeitadas.
3. O escalonador existente alcança uma fronteira cooperativa de syscall ou de
   espera. Nesse ponto, publica/sincroniza os mapeamentos de arquivo, executa
   sync no LKL e flush no handle de disco existente. Somente após sucesso marca
   a sessão como pausada e aguarda a retomada. Tarefas, contextos, TLS/FS virtual,
   bancos de memória, futex e descritores permanecem existentes.
4. O deferral UWP aguarda em um worker, sem manter o lock de renderização.
   O prazo é recalculado após a preparação da UI: no máximo três segundos,
   respeitando a margem de 150 ms para o deadline informado pelo sistema.

Timeout, erro de checkpoint/flush e exceções são registrados como falha. O pedido
é cancelado para impedir uma pausa tardia depois da retomada. Não há suspensão
forçada de uma thread dentro do kernel nem aprovação de uma pausa incompleta.
Código guest que não alcança fronteiras cooperativas pode exceder esse prazo.

## Retomada

O hook acorda o mesmo escalonador, renova o reset de entrada, valida o dispositivo
gráfico e reinicia a renderização quando a janela está visível. Os participantes
reconhecem a geração, verificam seu cookie TLS e solicitam novos frames. O
compositor usa o mecanismo existente de libweston para redesenhar a cena.
Esperas de I/O, poll e futex seguem os mecanismos de prazo existentes; prazos
vencidos são reavaliados após acordar.

Os logs continuam por callback e por `linux-runtime.jsonl` em
`ApplicationData::Current->LocalFolder`. Procure por `M9 suspend requested`,
`M9 disk checkpoint; status=0`, `M9 checkpoint ... active=1; paused=1`,
`M9 resumed` e pelas confirmações `lifecycle: role=... resumed=... tls=1`.
Um evento sem sessão ativa tem `active=0` e não comprova uma pausa de desktop.

Os papéis são: compositor 1, Files 2, Editor 4, Terminal 8 e sessiond 16. O mask
31 identifica os cinco participantes. Um aplicativo iniciado depois de um ciclo
pode registrar a geração anterior com `tls=0`, pois não participou daquele
checkpoint; isso não equivale à perda do TLS de um participante existente.

Se o sistema encerrar o processo suspenso, a próxima abertura inicia uma sessão
nova sobre o disco existente. O checkpoint preserva os arquivos e o rascunho em
`/home/.local/state/moco/recovery.txt`; não representa restauração de processos
Linux a partir de uma imagem de RAM.

## Validação por scripts sem instalação

```powershell
pwsh -File Linux-Xbox/tools/Test-M9Lifecycle.ps1
pwsh -File Linux-Xbox/tools/Test-M9Lifecycle.ps1 -NoBuild -NativeTls
pwsh -File Linux-Xbox/tools/Build-XboxAcceptancePackage.ps1 -Milestone M9
```

O teste principal mantém o desktop ativo, edita um rascunho e realiza dois ciclos
de pausa/retomada pelo backend TLS por software. Exige cinco confirmações, os
mesmos PIDs e cookies TLS, um único boot, entrada bloqueada durante a pausa e
entrada em minúsculas funcionando após liberar Shift. Também exige um frame
estável enquanto pausado e três readbacks WARP: inicial e após cada retomada.

Antes do primeiro resume, o teste copia um checkpoint consistente pelo próprio
handle exclusivo do disco. Em outro processo, verifica o filesystem e lê o
rascunho desse checkpoint, comprovando a gravação antes do logout normal. Essa
cópia é apenas um diagnóstico CLI; o hook UWP não copia o disco ao suspender.

Os testes de componentes cobrem timeout, confirmação obsoleta, erro de gravação,
cancelamento durante flush, entrada/console e preservação do boot. As regressões
M7/M6 continuam disponíveis em `Test-M8Preparation.ps1`.

## Validação física pendente

Os scripts exercitam o protocolo compartilhado e a apresentação offscreen no PC.
Os eventos reais de suspensão/retomada do UWP no Xbox ainda precisam ser testados.
Use o fluxo normal **Iniciar Linux / Abrir desktop**, mantenha aplicativos abertos
e um rascunho modificado, passe pelo dashboard e retorne ao app. Os fluxos M6 de
aceitação são automatizados e encerram a sessão ao final; o registro de suspensão
depois desse encerramento não valida M9 ativa.

O pacote Debug x64 assinado fica em `AppPackages/M9`, com os ELF/perfis atuais e
as dependências C++/CRT incluídas. Nenhum pacote ou certificado é instalado pelos
scripts de preparação e assinatura.
