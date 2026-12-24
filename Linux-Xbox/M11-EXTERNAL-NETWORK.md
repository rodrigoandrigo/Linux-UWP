# M11 — rede externa IPv4/IPv6, TCP, UDP e DNS

O backend de syscalls passa a atender AF_INET e AF_INET6 por uma ponte Winsock compatível com UWP. Sockets Unix permanecem no LKL. A pilha TCP/IP utilizada pela ponte é a do Windows; esta etapa não instala adaptador TAP, não cria uma segunda pilha IP no LKL e não altera a configuração de rede do sistema.

## Integração

`HostSocket` mantém um socket Windows não bloqueante e traduz a ABI Linux: famílias/endereço/scope ID, erros, opções, flags e resultados. A descrição é retida pela identidade de descritor existente. A tabela, dup, fork, threads, exec, CLOEXEC, transferências e pins de operações pendentes reutilizam o backend atual. Não há um segundo escalonador nem uma nova tabela de descritores.

Chamadas bloqueantes Linux cedem pelo mecanismo cooperativo existente. A thread do executor não fica bloqueada em connect/accept/recv/send do Windows. Poll/ppoll consultam a prontidão dos sockets; epoll mistura eventos de rede e descritores do LKL, com alternância para evitar inanição, LT/ET e ONESHOT.

Estão cobertos:

- TCP/UDP IPv4 e IPv6, cliente e bind/listen/accept/accept4;
- connect bloqueante/não bloqueante, endereço local/remoto e shutdown/EOF;
- read/write, readv/writev, sendto/recvfrom e sendmsg/recvmsg sem dados auxiliares de rede;
- MSG_PEEK, MSG_TRUNC em datagramas, MSG_NOSIGNAL, datagrama vazio, NONBLOCK e CLOEXEC;
- FIONREAD/FIONBIO, SO_ERROR com tradução/consumo de erro, timeouts de envio/recepção e opções TCP/IP básicas;
- interrupção por sinais, SA_RESTART quando aplicável, EFAULT antes de consumir dados e retenção de leitura pendente após close/reutilização do número do fd.

O manifesto inclui `privateNetworkClientServer` junto das capabilities de Internet existentes. Não foram alteradas regras de firewall ou exceções de loopback do AppContainer.

## DNS e musl

O boot prepara arquivos na raiz temporária Linux, sem recriar ou substituir o disco `/home`:

- `/etc/resolv.conf`: nameserver virtual `127.0.0.53`;
- `/etc/hosts`: nomes de loopback IPv4/IPv6;
- `/etc/services`: entradas básicas http/https/domain.

Consultas A/AAAA à ponte virtual usam **GetAddrInfoExW assíncrono**, seguindo o resolvedor configurado no Windows, sem fixar um provedor DNS externo. O caminho atende DNS UDP e DNS sobre TCP com framing, mantém IDs e endereço de origem e propaga falhas/NXDOMAIN. A musl continua usando seu getaddrinfo e os caminhos normais de socket/poll; não foi substituída por uma libc de teste. Respostas sintetizadas usam TTL zero; o cache e as políticas do resolvedor host permanecem sob controle do Windows.

Os resultados assíncronos pertencem a contextos retidos até conclusão; fechar a descrição cancela as consultas pendentes. Há limite de 16 consultas simultâneas no host e oito consultas UDP pendentes por descrição. Outros destinos DNS fornecidos pelo aplicativo seguem o transporte TCP/UDP normal.

## Limites

O executor continua cooperativo, com 64 tarefas e 64 descritores por tabela. A ponte limita a 256 descrições de socket IP abertas e a 1 MiB por operação de transferência. A rede continua sujeita a conectividade, capabilities e políticas do host.

Esta etapa não implementa raw sockets, ICMP/ping, AF_PACKET, AF_NETLINK, administração de interfaces/rotas Linux, opções multicast avançadas, dados auxiliares de IP, TCP Fast Open, MSG_OOB ou MSG_WAITALL. Opções/flags fora do contrato retornam erro explícito. Epoll com sockets da ponte aceita uso direto, mas a combinação com epoll aninhado é rejeitada com EOPNOTSUPP; as combinações já suportadas somente com descritores do LKL permanecem no caminho existente.

Uma sessão recuperada em novo processo cria novas conexões quando os aplicativos as solicitam. Conexões TCP anteriores não são reconstruídas nem comandos de rede repetidos automaticamente.

## Validação por scripts

```powershell
pwsh -NoProfile -File Linux-Xbox/tools/Test-LinuxNetwork.ps1 -Internet
pwsh -NoProfile -File Linux-Xbox/tools/Test-LinuxNotifications.ps1 -NoBuild
pwsh -NoProfile -File Linux-Xbox/tools/Test-M95Recovery.ps1 -NoBuild
pwsh -NoProfile -File Linux-Xbox/tools/Test-M8Preparation.ps1 -NoBuild
pwsh -NoProfile -File Linux-Xbox/tools/Build-XboxAcceptancePackage.ps1 -Milestone M11
```

O teste usa um ELF musl real, imagem descartável e servidores TCP/UDP Windows separados do ambiente Linux, em 127.0.0.1 e ::1. São 14 cenários principais e, com `-Internet`, dois adicionais:

1. TCP IPv4 e IPv6: connect, ET/ONESHOT, vetores, peek, EFAULT, timeout, progresso de filho, dup, SIGPIPE, shutdown e EOF;
2. UDP IPv4 e IPv6: limites de datagrama, origem, poll, FIONREAD, peek, truncamento, pacote vazio e socket conectado;
3. servidores TCP IPv4 e IPv6: bind/listen/accept4 e cliente filho;
4. DNS por UDP e TCP: consultas A/AAAA reais ao resolvedor host;
5. getaddrinfo da musl para example.com e propagação de NXDOMAIN;
6. argumentos inválidos, conexão recusada/SO_ERROR e epoll com eventfd e socket prontos;
7. socket conectado herdado por exec e CLOEXEC, em IPv4 e IPv6;
8. sinais e SA_RESTART durante leitura bloqueante;
9. leitura pendente com close/reutilização de fd por outra pthread;
10. com `-Internet`, DNS e HTTP HEAD reais para example.com por TCP IPv4 e TCP IPv6.

Os testes de Internet registram indisponibilidade de ambiente separadamente, sem transformá-la em aprovação da conexão. Os datagramas UDP são validados com servidores nativos locais; isso não representa uma medição de UDP pela WAN. Os resultados desta execução estão em `validation/m11-all-validation.json` e `validation/m11-summary.json`.

O pacote Debug x64 assinado fica em `AppPackages/M11`. A auditoria confere assinatura, hashes e fechamento das dependências, incluindo os runtimes no pacote e Ws2_32 como componente da plataforma Windows. Nenhum pacote/certificado é instalado ou registrado. A execução no AppContainer e no Xbox requer validação posterior; o sucesso dos scripts CLI não a substitui.

APIs e referências: [WSAPoll](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsapoll), [GetAddrInfoExW](https://learn.microsoft.com/en-us/windows/win32/api/ws2tcpip/nf-ws2tcpip-getaddrinfoexw) e [cancelamento de resolução](https://learn.microsoft.com/en-us/windows/win32/api/ws2tcpip/nf-ws2tcpip-getaddrinfoexcancel).
