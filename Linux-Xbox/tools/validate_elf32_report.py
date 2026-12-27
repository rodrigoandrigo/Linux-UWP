"""Validate evidence without equating a bounded CPU probe to a Linux runtime."""
import argparse,json
from pathlib import Path

def check(r,require_xbox=False,require_native=False):
    assert r['schema']=='moco-elf32-probe-v1' and r['milestone']=='M40'
    for key in ('machineEmulation','linuxI386Ready','linuxSyscallsExecuted','linuxGsTcbConfigured','gsBaseModified','i386ExceptionRecoveryValidated'):
        assert r[key] is False,key
    assert r['faultInjectionMode']=='x64-only'
    assert r['complete'] is True and r['collectionPassed'] is True
    assert r['hardwareExecuted']==(r['attempted'] and r['deviceFamily']=='Windows.Xbox')
    if require_xbox:assert r['deviceFamily']=='Windows.Xbox' and r['hardwareExecuted'] is True,'Not Xbox execution evidence'
    if require_native:assert r['attempted'] and r['arithmeticSupported'] and r['hostGsTlsSupported'] and r['host64ExceptionGuardPassed']
    if r['arithmeticSupported']:
        assert r['attempted'] and r['assetsLoaded']
        assert r['processId']>0 and r['logCallbacks']>0 and r['logRecords']>0 and not r['logErrors']
        selector=r['code32Selector'];assert selector&7==3
        descriptor=next(d['larAndLimit'] for d in r['descriptors'] if d['selector']==selector)
        assert descriptor>>32==0xffffffff and descriptor&0xfc00==0xf800 and descriptor&0x600000==0x400000
        assert len(r['workers'])==2
        a,b=r['workers'];assert a['threadId']!=b['threadId'] and a['gsBefore']!=b['gsBefore'] and a['stateAddress']!=b['stateAddress']
        for w in r['workers']:
            assert w['gsBefore']==w['gsAfter'] and 0x10000<=w['stateAddress']<0x80000000
            phases=w['phases'];assert len(phases)==4
            p=phases[0];assert p['stage']==2 and p['arithmetic']==0x12340001 and p['cs']==selector and not p['exception'] and p['hostRestored']
            if r['host64ExceptionGuardPassed']:
                p=phases[1];assert p['stage']==5 and p['exception']==0xc000001d and p['faultCs']==r['hostSegments']&0xffff and p['hostRestored']
            if r['hostGsTlsSupported']:
                for i,p in enumerate(phases[2:],1):
                    assert p['stage']==4 and not p['exception'] and p['hostRestored']
                    assert p['tlsCanary']==w['expectedCanary'] and p['tlsCounter']==i
                    assert p['tlsOffset']==(w['stateAddress']+64-(w['gsBefore']&0xffffffff))&0xffffffff
    return True

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('report',type=Path);p.add_argument('--require-xbox',action='store_true');p.add_argument('--require-native',action='store_true');a=p.parse_args()
    check(json.loads(a.report.read_text(encoding='utf-8-sig')),a.require_xbox,a.require_native)
    print('PASS: bounded native probe evidence; Linux i386/GS:0 and i386 exception recovery remain unvalidated')
