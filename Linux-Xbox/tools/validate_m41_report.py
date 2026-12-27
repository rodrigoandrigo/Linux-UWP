"""Validate M41 evidence while accepting a measured native capability block."""
import argparse,json
from pathlib import Path

def check(r,require_xbox=False):
    assert r['schema']=='moco-m41-probe-v1' and r['milestone']=='M41'
    for key in ('linuxI386Ready','machineEmulation','kernelBooted','disksModified','glibcTlsIntegrated'):assert r[key] is False
    assert r['complete'] and r['ownerPid'] and r['runId'] and r['ownerProcessRun']
    assert r['hardwareExecuted']==(r['baselinePassed'] and r['deviceFamily']=='Windows.Xbox')
    if require_xbox:assert r['deviceFamily']=='Windows.Xbox' and not r['forcedTlsPolicy'],'Not unforced Xbox evidence'
    assert r['linuxGsTcbProbePassed']==(r['tlsGs0Outcome']=='passed')
    if r['linuxGsTcbProbePassed']:
        assert not r['forcedTlsPolicy'] and r['baselinePassed']
        for w in r['workers']:
            assert w['attempted'] and w['cs']==r['code32Selector'] and w['stage']==7
            assert 0x10000<=w['tcb']<0x80000000 and w['tcb']==w['observedSelf']
            assert w['canary']==w['observedCanary'] and w['counter']==2
            assert w['hostRestored'] and w['gsBefore']==w['gsAfter']
    if r['tlsGs0Outcome']=='blocked-native-gs-base':assert not any(w['attempted'] for w in r['workers'])
    if r['collectedAfterNewOpening']:
        assert r['collectorPid'] and r['collectorProcessRun']!=r['ownerProcessRun']
        assert not r['sameProcessRecovery'] and not r['i386ExceptionRecoveryValidated']
    if r['i386ExceptionRecoveryValidated']:
        assert r['sameProcessRecovery'] and not r['collectedAfterNewOpening']
        assert r['handlerEntryObserved'] and r['handlerTraceValid'] and r['faultCode']==0xc000001d and r['faultCs']==r['code32Selector'] and r['faultIp'] and r['faultSp']
    else:assert not r['sameProcessRecovery']
    return True

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('report',type=Path);p.add_argument('--require-xbox',action='store_true');a=p.parse_args()
    check(json.loads(a.report.read_text(encoding='utf-8-sig')),a.require_xbox)
    print('PASS: measured GS:0 outcome and exception collection; no implied glibc or general i386 support')
