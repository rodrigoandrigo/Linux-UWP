# Botão de validação M6 persistência

1. Execute **Validar M6 inicial** e aguarde a conclusão.
2. Feche completamente o aplicativo e abra-o novamente.
3. Escolha **Validar M6 persistência (após reiniciar)**.

O novo botão chama `RequestXboxAcceptance(nullptr, true)`, reutilizando o driver
de aceitação e o modo `desktop-verify`. Ele usa o arquivo existente
`ApplicationData::Current->LocalFolder\linux-home-acceptance.img`. A preparação
de persistência apenas verifica a existência do arquivo, sem copiá-lo do seed,
apagá-lo ou substituí-lo. O disco normal do desktop permanece separado.

Se o disco estiver ausente, o botão informa que a M6 inicial é necessária e não
inicia o kernel. Ao iniciar M6, M7 ou outro boot Linux, o botão fica desabilitado
até abrir o app em um processo novo. Retomar uma instância suspensa não reinicia
o kernel LKL.

O resultado continua em `m6-acceptance.json`, com `phase: persistence`, e os
logs continuam nos callbacks e em `linux-runtime.jsonl`. Os testes manuais de
aceitação final permanecem pendentes mesmo após aprovação dessa fase.

## Verificação sem instalar

O helper de preparação do disco é compartilhado entre UWP e CLI. Os testes de
componentes verificam que a persistência mantém bytes e identidade do arquivo,
funciona sem seed e com acesso de escrita/exclusão bloqueado, e não recria um
disco ausente mesmo quando há seed disponível.

```powershell
MoCoLinux/src/colinux/os/uwp/kernel/build-host.cmd
Linux-Xbox/tools/Test-NativeHost.cmd
pwsh -File Linux-Xbox/tools/Test-M8Preparation.ps1 -NoBuild
pwsh -File Linux-Xbox/tools/Build-XboxAcceptancePackage.ps1 -Milestone M8 -OutputDirectory Linux-Xbox/AppPackages/M8-Persistence
```

A sequência por scripts inicia dois processos sobre o mesmo disco de teste:
o primeiro prepara a imagem e grava os dados; o segundo usa o helper no modo
persistência e verifica documentos, preferências, recuperação, BusyBox, captura
GPU e logout. O build Debug x64 valida a ligação XAML do novo botão. Não é
necessário instalar pacote ou certificado para essas verificações.
