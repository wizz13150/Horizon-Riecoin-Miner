param([switch]$Configure,[string]$Screenshot,[switch]$ExitAfterScreenshot,[int]$QaWidth=1280,[int]$QaHeight=768,[ValidateRange(100,600000)][int]$QaCaptureDelayMs=10000,[ValidateRange(-1,5)][int]$QaTab=-1)
# Horizon Riecoin: the Riecoin part of the Horizon RC9 launcher, unchanged; Gapcoin and Primecoin are gone.
. (Join-Path $PSScriptRoot 'portable-common.ps1')
$data=Get-HorizonData
if($Configure){$saved=& (Join-Path $PSScriptRoot 'configure.ps1');if($saved-ne $true){exit 2}}
# Opening the UI is not conditional on supplying accounts. Empty defaults stay
# disabled; never overwrite an existing profile or import a development account.
if(!(Test-Path -LiteralPath ($data+'\settings.json'))){
 Write-HorizonJson ($data+'\settings.json') @{gpu_uuid='';riecoin_address='';riecoin_host='Stelo.xyz';riecoin_port='2005';riecoin_worker='';riecoin_password=''}
}
if(!(Test-Path -LiteralPath ($data+'\riecoin-pool.json'))){Write-HorizonJson ($data+'\riecoin-pool.json') @{schema='riecoin-pool-config-v1';network='mainnet';host='Stelo.xyz';port=2005;payout_address='';credential_source=$data+'\riecoin-account.conf';network_mining_enabled=$false}}
if(!(Test-Path -LiteralPath ($data+'\riecoin-account.conf'))){[IO.File]::WriteAllText(($data+'\riecoin-account.conf'),"mode=pool`nhost=Stelo.xyz`nport=2005`npayout_address=`nusername=`npassword=`n",[Text.UTF8Encoding]::new($false))}
$settings=Read-HorizonJson ($data+'\settings.json');$devices=@(Get-HorizonDevices)
# Every override is private to this process and children. Nothing edits Windows defaults.
foreach($e in @(Get-ChildItem Env:|Where-Object {$_.Name-match '^(ASTRA_|GAPMINER_|HORIZON_|X\d\d\d_)'})){
 if($e.Name-ne 'HORIZON_RELEASE_DATA'){[Environment]::SetEnvironmentVariable($e.Name,$null,'Process')}
}
$env:PATH=$PSScriptRoot+';'+$PSScriptRoot+'\backend;'+$env:SystemRoot+'\System32;'+$env:SystemRoot+';'+$env:SystemRoot+'\System32\WindowsPowerShell\v1.0'
$env:QT_PLUGIN_PATH=$PSScriptRoot;$env:QT_QPA_PLATFORM_PLUGIN_PATH=$PSScriptRoot+'\platforms';$env:QT_QPA_PLATFORM='windows'
$env:HORIZON_PORTABLE_RELEASE='1';$env:HORIZON_RELEASE_DATA=$data;$env:HORIZON_RELEASE_RUNTIME=$PSScriptRoot
$env:HORIZON_RIECOIN_NATIVE_ATTACHMENT=$data+'\riecoin\native-cpu-attachment.json'
$env:HORIZON_UPTIME_STATE_DIR=$data+'\clocks';$env:HORIZON_RIECOIN_STATE_ROOT=$data+'\riecoin'
$env:HORIZON_RIECOIN_NETWORK_BACKEND=$PSScriptRoot+'\backend\riecoin-network-backend.exe'
$env:HORIZON_RIECOIN_NETWORK_STAGE=$PSScriptRoot+'\backend\astra-riecoin-r346-production.exe'
$env:HORIZON_RIECOIN_POOL_CONFIG=$data+'\riecoin-pool.json'
$env:HORIZON_RIECOIN_CREDENTIAL_FILE=$data+'\riecoin-account.conf'
$env:HORIZON_RIECOIN_PAYOUT_ADDRESS=$settings.riecoin_address
$env:HORIZON_RIECOIN_AUTOSTART_OFFLINE='0'
$env:HORIZON_RIECOIN_EXTERNAL_ATTACHMENTS=(@($env:HORIZON_RIECOIN_NATIVE_ATTACHMENT)+@($devices|ForEach-Object {$data+'\riecoin\'+$_.uuid+'\external-attachment.json'}) -join ';')
if($devices.Count){$env:HORIZON_RIECOIN_PRIMARY_GPU_UUID=$devices[0].uuid;$env:HORIZON_RIECOIN_PRIMARY_GPU_PCI=$devices[0].pci}
if($devices.Count-gt 1){$env:HORIZON_RIECOIN_SECONDARY_GPU_UUID=$devices[1].uuid;$env:HORIZON_RIECOIN_SECONDARY_GPU_PCI=$devices[1].pci}
$env:CUDA_DEVICE_ORDER='PCI_BUS_ID'
# GPU visibility is NOT narrowed for the UI: its cards must enumerate the complete machine.
[Environment]::SetEnvironmentVariable('CUDA_VISIBLE_DEVICES',$null,'Process')
$exe=Join-Path $PSScriptRoot 'GapMiner-Horizon.exe';$argv=@()
if($Screenshot){
 $env:HORIZON_QA_VIEW_WIDTH=[string]$QaWidth;$env:HORIZON_QA_VIEW_HEIGHT=[string]$QaHeight
 $argv+=@('--screenshot',[IO.Path]::GetFullPath($Screenshot),'--qa-capture-delay-ms',[string]$QaCaptureDelayMs);if($ExitAfterScreenshot){$argv+='--exit-after-screenshot'};if($QaTab -ge 0){$argv+=@('--qa-tab',[string]$QaTab)}
}
if($argv.Count){$p=Start-Process -FilePath $exe -ArgumentList (Join-HorizonArguments $argv) -WorkingDirectory $PSScriptRoot -PassThru -WindowStyle Normal}
else{$p=Start-Process -FilePath $exe -WorkingDirectory $PSScriptRoot -PassThru -WindowStyle Normal}
if($ExitAfterScreenshot){$p.WaitForExit();exit $p.ExitCode}
