"""Loopback-only Device Portal protocol fixture; never Xbox hardware evidence."""
import argparse, email.parser, email.policy, http.server, json, struct, threading, urllib.parse
from pathlib import Path
p=argparse.ArgumentParser(); p.add_argument('--ready',required=True); p.add_argument('--mode',required=True)
a=p.parse_args(); folder=Path(a.ready).parent; records=[]; launched=False; pending='existing request' if a.mode=='pending' else None; nonce=''; phase=''; process_reads=0
identity='cf54bea0-99ed-4294-8b71-0439d05fb5df'; package=identity+'_1.0.0.0_x64__mock'; family=identity+'_mock'
class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args): pass
    def do_GET(self): self.handle_request('GET')
    def do_POST(self): self.handle_request('POST')
    def do_DELETE(self): self.handle_request('DELETE')
    def handle_request(self,method):
        global launched,pending,nonce,phase,process_reads
        parsed=urllib.parse.urlsplit(self.path); query=urllib.parse.parse_qs(parsed.query)
        body=self.rfile.read(int(self.headers.get('Content-Length','0')))
        records.append({'method':method,'path':parsed.path,'query':query,'csrf':self.headers.get('X-CSRF-Token')})
        if parsed.path=='/shutdown':
            self.reply(200,{}); threading.Thread(target=self.server.shutdown,daemon=True).start(); return
        if method!='GET' and self.headers.get('X-CSRF-Token')!='mock-xsrf': self.reply(403,{}); return
        if parsed.path=='/api/os/devicefamily':
            self.reply(200,{'DeviceType':'Windows.Desktop' if a.mode in ('wrong-device','m6-wrong-device') else 'Windows.Xbox'},cookie=True); return
        if parsed.path=='/api/app/packagemanager/packages':
            self.reply(200,{'InstalledPackages':[{'Name':identity,'PackageFullName':package,'PackageFamilyName':family}]}); return
        if parsed.path=='/api/resourcemanager/processes':
            process_reads+=1
            process_id=4243 if a.mode=='ownership' and process_reads>=3 else 4242
            self.reply(200,{'Processes':[{'PackageFullName':package,'ImageName':'Linux-Xbox.exe','ProcessId':process_id}] if (launched and a.mode!='exited') or a.mode=='running' else []}); return
        if parsed.path=='/api/taskmanager/app':
            import base64
            assert base64.b64decode(query['package'][0]).decode()==package
            if method=='POST':
                assert base64.b64decode(query['appid'][0]).decode()==family+'!App'
                assert pending
                if a.mode.startswith('m6-'):
                    assert pending.startswith('MOCO_XBOX_ACCEPTANCE_V1\n')
                    nonce,phase=pending.splitlines()[1:3]
                else:
                    assert pending.startswith('MOCO_LINUX_TEST_V1\n')
                    nonce=pending.splitlines()[1].split()[1].removesuffix('-begin')
                pending=None; launched=True
            elif method=='DELETE': launched=False
            self.reply(200,{}); return
        if parsed.path=='/api/filesystem/apps/file':
            assert query['knownfolderid']==['LocalAppData'] and query['packagefullname']==[package] and query['path']==['/LocalState']
            if method=='POST':
                assert query['extract']==['false']
                message=email.parser.BytesParser(policy=email.policy.default).parsebytes(('Content-Type: '+self.headers['Content-Type']+'\r\n\r\n').encode()+body)
                parts=list(message.iter_parts()); assert len(parts)==1 and parts[0].get_filename()==('linux-xbox-acceptance.txt' if a.mode.startswith('m6-') else 'linux-portal-test.txt')
                pending=parts[0].get_payload(decode=True).decode(); self.reply(200,{}); return
            name=query['filename'][0]
            if name in ('linux-portal-test.txt','linux-xbox-acceptance.txt'): self.reply(200,pending,'text/plain') if pending else self.reply(404,{}); return
            if not launched: self.reply(404,{}); return
            if a.mode.startswith('m6-'):
                if name=='m6-acceptance.json':
                    report=dict(schema='moco-xbox-acceptance-v1',nonce='old' if a.mode=='m6-stale' else nonce,phase=phase,complete=True,
                        functionalPassed=a.mode!='m6-failure',hardwareFunctionalPassed=a.mode!='m6-failure',gpuPassed=True,smokePassed=True,fsgsbase=True,lifecycleStable=True,
                        deviceFamily='Windows.Xbox',kernelStatus=0,terminalExit=0,halt=0,mount=0,unmount=0,sync=0,flush=0,logErrors=0,logCallbacks=100,logRecords=100,
                        memoryLimitBefore=1024,memoryLimitAfter=1024,memoryBefore=256,memoryAfter=512,acceptanceComplete=False,manualGates=['suspend-resume','memory-pressure','long-soak','physical-input'])
                    self.reply(200,report);return
                if name=='linux-runtime.jsonl':
                    text=''.join(json.dumps(dict(request=nonce,channel=c,message=f'M6 {phase} begin' if c=='acceptance' else 'mock'))+'\n' for c in ['acceptance','kernel','guest','resources','presentation'])
                    self.reply(200,text,'text/plain');return
                if name=='m6-framebuffer.bgra':self.reply(200,bytes([99,69,35,255])*(1280*720),'application/octet-stream');return
                if name=='m6-gpu.bmp':
                    pixels=bytes([99,69,35,255])*(320*180)
                    bitmap=b'BM'+struct.pack('<IHHI',54+len(pixels),0,0,54)+struct.pack('<IiiHHIIiiII',40,320,-180,1,32,0,len(pixels),0,0,0,0)+pixels
                    self.reply(200,bitmap,'application/octet-stream');return
            if name=='linux-portal-live.log':
                self.reply(200,f'PORTAL REQUEST {nonce}\nHOST pid=4242; fsgsbase=1; stage=before-kernel\n','text/plain'); return
            if name=='linux-session.log' and a.mode=='no-report': self.reply(404,{}); return
            if name=='linux-session.log' and a.mode=='early-failure':
                self.reply(200,f'PORTAL REQUEST {nonce}\nSESSION status=-5; terminal=-95; exit=0; syscalls=0; framebuffer=0; halt=0; render=0; mount=0; unmount=0; flush=0; sync=0; exec=0; fault=0x0;\nSESSION COMPLETE\n','text/plain'); return
            if name=='linux-session.log':
                key='stale-report' if a.mode=='stale' else nonce
                text=f'{key}-begin\nLinux 6.12.0 x86_64\n{key}-shell\nshell: encerrado; codigo=0\ndesktop: file created\narquivo-criado-pela-interface-linux\n{key}-end\nSESSION status=0; terminal=0; exit=0; syscalls=100; framebuffer=1; halt=0; render=0; mount=0; unmount=0; flush=0; sync=0; exec=1; fault=0x0;\nSESSION COMPLETE\n'
                self.reply(200,text,'text/plain'); return
            if name=='linux-kernel-session.log': self.reply(200,'Linux version 6.12.0\n','text/plain'); return
            if name=='linux-framebuffer.bmp':
                pixels=bytes([84,57,34,255])*(320*180)
                bitmap=b'BM'+struct.pack('<IHHI',54+len(pixels),0,0,54)+struct.pack('<IiiHHIIiiII',40,320,180,1,32,0,len(pixels),0,0,0,0)+pixels
                self.reply(200,bitmap,'application/octet-stream'); return
        self.reply(404,{})
    def reply(self,status,value,content_type='application/json',cookie=False):
        data=value if isinstance(value,bytes) else (json.dumps(value) if content_type=='application/json' else value).encode()
        self.send_response(status); self.send_header('Content-Type',content_type); self.send_header('Content-Length',str(len(data)))
        if cookie: self.send_header('Set-Cookie','CSRF-Token=mock-xsrf; Path=/')
        self.end_headers(); self.wfile.write(data)
server=http.server.ThreadingHTTPServer(('127.0.0.1',0),Handler)
Path(a.ready).write_text(json.dumps({'port':server.server_port}))
try: server.serve_forever()
finally:
    server.server_close(); (folder/'requests.json').write_text(json.dumps(records,indent=2))
