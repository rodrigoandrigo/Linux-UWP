# SPDX-License-Identifier: GPL-2.0-or-later
import json,socket,socketserver,threading,time,sys
from pathlib import Path
work=Path(sys.argv[1]);lock=threading.Lock();counts={'tcp4':0,'tcp6':0,'udp4':0,'udp6':0}
class Tcp(socketserver.BaseRequestHandler):
 def handle(self):
  pending=b''
  while True:
   data=self.request.recv(4096)
   if not data:return
   pending+=data
   while b'\n' in pending:
    line,pending=pending.split(b'\n',1);line+=b'\n'
    if line==b'delay\n':time.sleep(.15)
    if line==b'pins\n':time.sleep(.5)
    self.request.sendall(line)
    with lock:counts[self.server.key]+=1
class Udp(socketserver.BaseRequestHandler):
 def handle(self):
  data,sock=self.request;sock.sendto(data,self.client_address)
  with lock:counts[self.server.key]+=1
class Tcp4(socketserver.ThreadingTCPServer):daemon_threads=True;allow_reuse_address=True
class Tcp6(Tcp4):address_family=socket.AF_INET6
class Udp4(socketserver.ThreadingUDPServer):daemon_threads=True
class Udp6(Udp4):address_family=socket.AF_INET6
servers=[];ports={}
try:
 for kind,cls,host,handler in [('tcp4',Tcp4,'127.0.0.1',Tcp),('tcp6',Tcp6,'::1',Tcp),('udp4',Udp4,'127.0.0.1',Udp),('udp6',Udp6,'::1',Udp)]:
  server=cls((host,0),handler);server.key=kind;servers.append(server);ports[kind]=server.server_address[1]
  threading.Thread(target=server.serve_forever,daemon=True).start()
 (work/'servers.json').write_text(json.dumps(ports),encoding='utf-8')
 while not (work/'stop-servers').exists():time.sleep(.05)
finally:
 for server in servers:server.shutdown();server.server_close()
 (work/'server-counts.json').write_text(json.dumps(counts),encoding='utf-8')
