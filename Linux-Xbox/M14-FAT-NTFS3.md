# M14 — FAT e NTFS3 no LKL/UWP

O kernel passa a incluir FAT, MSDOS, VFAT e NTFS3 como componentes estáticos. A sessão preserva o disco Minix em `/home` e pode montar uma segunda imagem de volume FAT12/FAT16/FAT32 ou NTFS em `/mnt/data`. As operações são executadas pelos drivers reais do Linux 6.12 preparado neste checkout.

## Integração e uso no aplicativo

O transporte existente `BlockImage` foi ampliado para dois discos, mantendo as verificações de tamanho, alinhamento, limites, compartilhamento exclusivo para escrita e APIs UWP `CreateFileFromAppW`/`ReadFile`/`WriteFile`. O driver de blocos LKL existente identifica cada disco e informa corretamente seu estado somente leitura. Não há outro driver FAT/NTFS implementado em C++ nem uma segunda pilha de armazenamento.

Na sessão normal e na recuperação da sessão:

1. Forneça uma imagem de **volume** existente em `ApplicationData::Current->LocalFolder/linux-data.img` antes de iniciar o kernel.
2. Sem outro arquivo, o volume será montado **somente leitura**, em `/mnt/data`.
3. Para habilitar gravação, crie também `linux-data.writable` no mesmo LocalFolder antes da abertura da sessão. A presença de um diretório com esse nome não habilita escrita.
4. Acesse os arquivos pelo terminal Linux ou por aplicativos usando o VFS existente. Reinicie o processo para trocar a imagem ou a política de abertura do transporte.

Esses arquivos não são criados pelo aplicativo. O código nunca formata, substitui ou recria a imagem de dados. O disco `/home` continua usando a imagem Minix existente; as rotinas controladas de aceitação M6/M9 não passam a importar automaticamente o volume opcional. A imagem de dados não é incorporada ao checkpoint de recuperação de `/home`.

A API `DataVolume` também permite escolher `auto`, `vfat`, `msdos` ou `ntfs3` e o modo somente leitura. A detecção inicial verifica assinatura/BPB e limites básicos; o driver Linux valida o sistema de arquivos na montagem. Divergência de tipo, formato desconhecido ou erro de montagem interrompem a sessão solicitada e registram o erro, evitando que uma escrita destinada ao volume caia silenciosamente na raiz temporária.

`CONFIG_NLS_CODEPAGE_437`, `CONFIG_NLS_ISO8859_1`, `CONFIG_NLS_UTF8` e `CONFIG_FAT_DEFAULT_UTF8` estão embutidos. VFAT usa `utf8=1,shortname=mixed,errors=remount-ro`; NTFS3 usa `iocharset=utf8,windows_names,nocase`. Não se usa `force` automaticamente. `CONFIG_NTFS3_LZX_XPRESS` também está compilado; arquivos comprimidos LZX/Xpress não fazem parte dos fixtures de aceitação desta etapa.

## Syscalls, persistência e encerramento

O adaptador nativo ganhou `statfs`/`fstatfs` com layout Linux x64, `sync`/`syncfs`, `mount` e `umount2`, sempre copiando argumentos Linux antes de chamar o LKL. `mount` atende os tipos locais `minix`, `vfat`, `msdos`, `ntfs3` e `tmpfs`, além de remontagem com tipo nulo. Os namespaces de montagem continuam compartilhados, conforme o modelo atual do executor.

Os mecanismos de descritores, diretórios relativos, ELF/perfis e mapeamentos por arquivo continuam sendo os anteriores. Foram validados `mmap(MAP_SHARED)`/`msync`, execução de ELF perfilado a partir do volume, metadados, nomes longos, UTF-8, truncamento, renomeação e persistência após novo processo.

`FlushKernelDisk` agora descarrega os dois transportes. Os hooks existentes de checkpoint/suspensão continuam executando `sync` do Linux e flush dos arquivos host. No encerramento, o volume de dados é desmontado antes de `/home`, ainda com o transporte aberto.

A validação independente revelou que threads host do LKL carregam `PF_KTHREAD`: o caminho padrão podia adiar o último `fput`/`mntput` até depois da parada do kernel, deixando o FAT marcado como sujo apesar do retorno de `umount`. A adaptação usa o **`task_work_run` já presente no retorno de syscall** para threads `TIF_HOST_THREAD`. Kthreads internos preservam o caminho normal. Isso permite concluir a limpeza e a marcação de volume limpo antes do halt, sem temporizadores artificiais ou alteração manual do dirty bit.

Os eventos de detecção, montagem e desmontagem usam os logs existentes por callback e arquivo no LocalFolder. `KernelBootResult` informa driver, modo e erros de montagem/desmontagem do volume adicional.

## Validação reproduzível

```powershell
./tools/Build-FilesystemTestTools.ps1
../MoCoLinux/src/colinux/os/uwp/kernel/Prepare-LklKernel.ps1
./tools/Test-FatNtfs3.ps1
./tools/Test-LinuxFilesystem.ps1 -NoBuild -HostOnly
./tools/Test-LinuxAlsa.ps1 -NoBuild
./tools/Test-LinuxAudio.ps1 -NoBuild
./tools/Test-LinuxNotifications.ps1 -NoBuild
./tools/Test-LinuxNetwork.ps1 -NoBuild
./tools/Test-M8Preparation.ps1 -NoBuild
./tools/Test-M94Functional.ps1 -NoBuild
./tools/Test-M95Recovery.ps1 -NoBuild
./tools/Build-XboxAcceptancePackage.ps1 -Milestone M14
```

`Test-FatNtfs3.ps1` cria somente imagens descartáveis. São 22 verificações positivas: quatro fases para FAT12, FAT16, FAT32 e NTFS3 (escrita inicial, nova abertura, remontagem ro/rw e transporte somente leitura), quatro verificações independentes, MSDOS 8.3 explícito e leitura independente do conteúdo NTFS com `ntfscat`. Mais cinco negativos rejeitam tipo incompatível e superbloco inválido, verificando que as imagens rejeitadas permanecem iguais.

As fases confirmam o tipo real retornado por `statfs`, disco `/home` separado, 262.181 bytes com padrão verificável, alteração por `mmap`, nomes `ç/ã/õ`, enumeração, renomeação entre diretórios, extensão/truncamento com leitura de zeros, erro em nomes inválidos, execução ELF e bloqueio de remontagem gravável quando o transporte foi aberto somente leitura. A imagem ro é comparada byte a byte por SHA256 antes/depois. A comparação de nomes VFAT verifica dobramento ASCII e preservação UTF-8; não promete dobramento geral de maiúsculas Unicode no VFAT.

Os verificadores `fsck.fat -n` e `ntfsfix -n` não efetuam reparos e seus arquivos também são comparados antes/depois. `ntfsfix` é uma verificação limitada de metadados NTFS, não um substituto completo do `chkdsk`. `ntfscat` verifica separadamente todos os bytes do arquivo com nome UTF-8 escrito pelo NTFS3. O disco Minix também passa por `fsck.minix` em cópia descartável.

`dosfstools` e `ntfsprogs` são compilados localmente apenas para preparar/verificar fixtures, com URLs e SHA256 fixados. O build não executa `make install`; essas ferramentas não são dependências de runtime e não são incluídas no MSIX. Nenhum volume do Windows é montado ou formatado pelos testes.

## Pacote e limites

O pacote Debug x64 assinado inclui o kernel estático com os drivers, NLS e bibliotecas existentes, sem dependências externas de pacote framework. `Assets/LinuxKernel` registra configuração, licença, pin de fonte e hash do objeto do kernel. A auditoria exige FAT/VFAT/NTFS3 embutidos (`=y`), rejeita dependência de módulo externo, compara os arquivos atuais e verifica assinatura e hashes. Os fixtures de testes ficam fora do pacote.

Os relatórios são `validation/m14-all-validation.json` e `validation/m14-summary.json`. O pacote é `AppPackages/M14/Linux-Xbox_M14_1.0.0.0_x64_Debug.msix`. Não houve instalação de MSIX ou certificado.

O transporte continua sendo uma imagem de volume em arquivo acessível ao UWP. Não foi implementado acesso bruto a pendrives/discos físicos, seleção de partições MBR/GPT, formatação no aplicativo, exFAT ou recuperação de volumes danificados. Os limites e erros POSIX do FAT são os do driver Linux; não são emulados hardlinks, symlinks ou permissões Unix que o FAT não armazena. A saída em hardware Xbox/AppContainer e mídias externas reais permanece pendente de coleta no console.

Referências: [drivers de sistemas de arquivos Linux](https://docs.kernel.org/filesystems/index.html), [NTFS3](https://docs.kernel.org/filesystems/ntfs3.html), [dosfstools](https://github.com/dosfstools/dosfstools), [ntfsprogs](https://github.com/tuxera/ntfs-3g). Os tipos montados e as garantias verificadas acima vêm dos testes deste checkout.
