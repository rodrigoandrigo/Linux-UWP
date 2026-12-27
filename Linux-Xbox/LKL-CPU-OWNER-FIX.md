# Correção do panic de proprietário da CPU LKL

A causa identificada é uma leitura fora do buffer das opções de mount/remount.
Linux copy_mount_options copia PAGE_SIZE (4096 bytes), enquanto a ponte passava
std::string::c_str() de poucas dezenas de bytes. No fim de uma página de heap,
o memcpy alcançava memória não mapeada. A captura nativa mostrava r8=0x1000,
r9=0xd50 e o endereço de falha no limite da página de origem.

A exceção escapava da execução do kernel pela fronteira do executor nativo.
A thread voltava ao host ainda com uma referência de CPU retida; a limpeza TLS
entrava em del_host_task e elevava o contador a 2. O panic era uma consequência,
não uma justificativa para remover o invariante ou zerar seu contador.

mount_options.h centraliza o buffer de página zerado. A montagem solicitada
pelo guest, as montagens internas e o FUSE usam a mesma adaptação. Opções nulas
continuam nulas e opções excessivas são recusadas. As alterações experimentais
de IRQ/escalonador desta investigação foram retiradas. Os mecanismos de CPU
que já existiam no checkout foram preservados.

A validação reutiliza Test-LklParallel.ps1 e discos descartáveis independentes
por worker, além das regressões FAT/NTFS3, USB e TLS/M6. O pacote preserva o
trabalho M18 já presente no checkout. Nenhuma instalação é necessária.
