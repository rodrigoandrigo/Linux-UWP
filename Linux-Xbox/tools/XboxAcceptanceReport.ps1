function Assert-XboxAcceptanceReport {
 param([Parameter(Mandatory)]$Report,[Parameter(Mandatory)][string]$Nonce,[Parameter(Mandatory)][ValidateSet('initial','persistence')][string]$Phase)
 if($Report.schema -cne 'moco-xbox-acceptance-v1' -or $Report.nonce -cne $Nonce -or $Report.phase -cne $Phase){throw 'Stale or mismatched Xbox acceptance report'}
 foreach($name in @('complete','functionalPassed','hardwareFunctionalPassed','gpuPassed','smokePassed','lifecycleStable')) {if($Report.$name -isnot [bool] -or !$Report.$name){throw "Xbox gate failed: $name"}}
 if($Report.tlsBackend -ceq 'software') {if($Report.runtimeVersion -cne 'M8' -or [long]$Report.softwareTlsInstructions -le 0){throw 'Missing software TLS evidence'}} elseif($Report.fsgsbase -cne $true) {throw 'Native FS unavailable'}
 if($Report.deviceFamily -cne 'Windows.Xbox'){throw 'Report is not from Windows.Xbox'}
 foreach($name in @('kernelStatus','terminalExit','halt','mount','unmount','sync','flush','logErrors')) {if($null -eq $Report.$name -or [long]$Report.$name -ne 0){throw "Xbox status failed: $name"}}
 if([long]$Report.logCallbacks -le 0 -or [long]$Report.logRecords -lt [long]$Report.logCallbacks){throw 'Missing log callback evidence'}
 if([long]$Report.memoryLimitBefore -le 0 -or [long]$Report.memoryLimitAfter -le 0 -or [long]$Report.memoryBefore -le 0 -or [long]$Report.memoryAfter -le 0 -or [long]$Report.memoryBefore -gt [long]$Report.memoryLimitBefore -or [long]$Report.memoryAfter -gt [long]$Report.memoryLimitAfter){throw 'Invalid memory budget evidence'}
 if($Report.acceptanceComplete -isnot [bool] -or $Report.acceptanceComplete){throw 'Automated run must leave manual acceptance gates pending'}
 foreach($gate in @('suspend-resume','memory-pressure','long-soak','physical-input')) {if($gate -notin $Report.manualGates){throw "Missing manual gate: $gate"}}
 return $true
}
