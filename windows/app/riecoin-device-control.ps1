param([Parameter(Mandatory=$true)][string]$GpuUuid,[Parameter(Mandatory=$true)][ValidateSet('start','stop','status')][string]$Action)
. (Join-Path $PSScriptRoot 'portable-common.ps1')
. (Join-Path $PSScriptRoot 'prepare-riecoin-data.ps1')
Assert-HorizonGpuUuid $GpuUuid
# Stopping an owned process must still work after the GPU driver disappears.
$data=Get-HorizonData;$dir=Join-Path $data ('riecoin\'+$GpuUuid)
[void][IO.Directory]::CreateDirectory($dir)
$mutex=[Threading.Mutex]::new($false,('Local\HorizonRC2-'+$GpuUuid.ToLowerInvariant()));$locked=$false
$leasePath=Join-Path $dir 'owner.json';$manifestPath=Join-Path $dir 'external-attachment.json'
try{
 try{$locked=$mutex.WaitOne(0)}catch [Threading.AbandonedMutexException]{$locked=$true};if(!$locked){throw 'A device transition is already in progress.'}
 $lease=$null;$owner=$null
 if(Test-Path -LiteralPath $leasePath){$lease=Read-HorizonJson $leasePath;$owner=Get-HorizonOwner $lease}
 if($Action-eq 'status'){@{running=[bool]$owner;gpu_uuid=$GpuUuid;version='R346'}|ConvertTo-Json -Compress;exit 0}
 if($Action-eq 'stop'){
  if($owner){Write-HorizonJson ($lease.live_state+'\stop-request.json') @{schema='riecoin-graceful-stop-v1';action='drain';backend_pid=$owner.Id;control_token=$lease.control_token;request_id=[Guid]::NewGuid().ToString('N')}
   if(!$owner.WaitForExit(180000)){throw 'Graceful drain remains pending. The miner was not force-terminated.'}}
  exit 0
 }
 if($owner){exit 0}
 $device=Get-HorizonGpu $GpuUuid
 # Tab 02 profiles: a card whose profile names another pool account starts on that account's own file. The window sets
 # HORIZON_RIECOIN_CARD_POOL_CONFIG for this start only; the file must sit in this profile's riecoin-accounts folder.
 $poolFile=Join-Path $data 'riecoin-pool.json';$cardPool=[Environment]::GetEnvironmentVariable('HORIZON_RIECOIN_CARD_POOL_CONFIG')
 if($cardPool){$cardPool=[IO.Path]::GetFullPath($cardPool);if(!$cardPool.StartsWith((Join-Path $data 'riecoin-accounts')+'\',[StringComparison]::OrdinalIgnoreCase)-or !(Test-Path -LiteralPath $cardPool -PathType Leaf)){throw 'The pool account of this card profile is missing. Save the profiles again in CONFIG.'};$poolFile=$cardPool}
 $base=Read-HorizonJson $poolFile
 if(!$base.network_mining_enabled){throw 'Configure and enable your Riecoin pool first.'}
 Assert-HorizonCudaSupport $device 'Riecoin R346'
 $credential=[IO.Path]::GetFullPath($base.credential_source)
 if(!(Test-Path -LiteralPath $credential)){throw 'Riecoin pool credentials are missing. Open CONFIGURE.'}
 $backend=Join-Path $PSScriptRoot 'backend\riecoin-network-backend.exe'
 $packagedStage=Join-Path $PSScriptRoot 'backend\astra-riecoin-r346-production.exe'
 $backendSha='69C5180BC0A14A7ED7946DFCCA7E132C28C49D01DB64292245F8CA42275C77EE'
 $stageSha='A6420C74ED130089682916B37EE2F05A7F139436059F851C3777F05AD215D36F'
 Assert-HorizonHash $backend $backendSha;Assert-HorizonHash $packagedStage $stageSha
 $immutable=Initialize-HorizonRiecoinData
 $stage=Join-Path $immutable 'backend\astra-riecoin-r346-production.exe';Assert-HorizonHash $stage $stageSha
 $run=Join-Path $dir ([DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ')+'-'+[Guid]::NewGuid().ToString('N').Substring(0,8))
 $state=Join-Path $run 'live-state';[void][IO.Directory]::CreateDirectory($state)
 $base|Add-Member -NotePropertyName gpu_uuid -NotePropertyValue $device.uuid -Force
 $base|Add-Member -NotePropertyName gpu_pci -NotePropertyValue $device.pci -Force
 $base.credential_source=$credential;$config=Join-Path $run 'pool.json';Write-HorizonJson $config $base
 # Independent per-device CUDA namespace. Do not inherit a profiler/test override.
 foreach($e in @(Get-ChildItem Env:|Where-Object {$_.Name-like 'ASTRA_*'})){[Environment]::SetEnvironmentVariable($e.Name,$null,'Process')}
 $env:CUDA_DEVICE_ORDER='PCI_BUS_ID';$env:CUDA_VISIBLE_DEVICES=$device.uuid
 $env:ASTRA_CUDA_WAIT_POLICY='block';$env:ASTRA_A95_PLANES='32';$env:ASTRA_A93_FRONTIER_GROUPS='8';$env:ASTRA_R178_PHASES='1';$env:ASTRA_A93_AUDIT='0';$env:ASTRA_A94_DIAGNOSTIC='0'
 # RC8 (2026-12-10): engine switches measured on an RTX 3090 against the live pool; see docs/CHANGELOG-RC8.md.
 foreach($kv in 'ASTRA_CLAUDE_DEEP_OCCUPANCY=1;ASTRA_CLAUDE_MIDDLE_OCCUPANCY=1;ASTRA_CLAUDE_ROOT_PLANE_THREADS=1024;ASTRA_CLAUDE_DENSE_MIN_BITS=288;ASTRA_CLAUDE_WIDE_LOW_PRIMORIAL=1;ASTRA_R105_OWNED_BANK=1;ASTRA_R101_EAGER_Q0=1;ASTRA_R103_SEPARATE_OBSERVERS=1;ASTRA_CLAUDE_BANK_DENSE=1;ASTRA_R100_BANK_DEPENDENCIES=1;ASTRA_R60_PACKET_SLOTS=8;ASTRA_CLAUDE_TAIL_THRESHOLD=4096;ASTRA_CLAUDE_TAIL_WAIT_MS=1000;ASTRA_CLAUDE_Q1_WAIT_MS=1000;ASTRA_M183_FUSED_PACK_TERMINAL_COUNT=1;ASTRA_CLAUDE_TEST_WORDS=auto;ASTRA_CLAUDE_TEST_MEMBERS=36;ASTRA_A13_ROWS=1;ASTRA_A13_V0_PLANES=8;ASTRA_A16=1;ASTRA_A21=1;ASTRA_A21_ABBA=0;ASTRA_A21_FUSE=1;ASTRA_A21_PAIR=1;ASTRA_A21_WORKER=0;ASTRA_A21_VERIFY=0;ASTRA_A15_DEPTH_G=16;ASTRA_C8_J=1'.Split(';')){$kvp=$kv.Split('=');[Environment]::SetEnvironmentVariable($kvp[0],$kvp[1],'Process')} 
 # Horizon RC9 / A21bk. Device memory admission and RC8 fallback stay in A16Plan.
 [Environment]::SetEnvironmentVariable('ASTRA_R345_OVERLAP',$null,'Process')
 $rc9Bands=[IO.Path]::Combine($PSScriptRoot,'backend','bandes-profondes')
 # RC9: the eight deep bands (primes 8-16 G) are built once on first start; the engine checks their SHA-256.
 if(@(Get-ChildItem -LiteralPath $rc9Bands -Filter 'deltaG-*.u32' -EA SilentlyContinue).Count -ne 8){[void][IO.Directory]::CreateDirectory($rc9Bands);& ([IO.Path]::Combine($PSScriptRoot,'backend','bandes-profondes.exe')) 8 16 $rc9Bands|Out-Null;if($LASTEXITCODE){throw 'RC9 band generation failed'}}
 [Environment]::SetEnvironmentVariable('ASTRA_A15_DIR',$rc9Bands,'Process')
 # RC9: one optimized path on every card. The deep sieve depth follows the free memory of the card (13 Dec, RTX 3090, 1132 bits: 16 G = 16.5 GB, 12 G = 13.8 GB, 8 G without pair = 11.2 GB).
 $rc9Free=0;try{$rc9Free=[int]((& nvidia-smi "--id=$($device.uuid)" --query-gpu=memory.free --format=csv,noheader,nounits|Select-Object -First 1).Trim())}catch{$rc9Free=0}
 if($rc9Free -ge 18500){$rc9Depth='16';$rc9Pair='1'}elseif($rc9Free -ge 15000){$rc9Depth='12';$rc9Pair='1'}else{$rc9Depth='8';$rc9Pair='0'}
 [Environment]::SetEnvironmentVariable('ASTRA_A15_DEPTH_G',$rc9Depth,'Process');[Environment]::SetEnvironmentVariable('ASTRA_A21_PAIR',$rc9Pair,'Process')

 $env:PATH=$PSScriptRoot+'\backend;'+$PSScriptRoot+';'+$env:PATH
 $env:HORIZON_RIECOIN_DATA=Join-Path $immutable 'data\riecoin'
 $env:HORIZON_RIECOIN_BASIS=Join-Path $immutable 'backend\riecoin-prime-inverse-cache-v1\154529a28f6b8356b2c6a20635a29d1f878b836bf63388a74f615c5d36e42ca7.rcpi'
 $help=& $stage --help 2>&1;if($LASTEXITCODE-ne 0-or -not($help-match '--network-batch')){throw 'R346 cannot load its dependencies or its entry point.'}
 $basis=Join-Path $PSScriptRoot 'backend\r189_basis_owner.exe';$basisSha='31DA8613D55F20DA62BEA53A7BC70CAF77C60F23A056AB6C76CC7401EC4BCB01'
 $cache=$env:HORIZON_RIECOIN_BASIS;Assert-HorizonHash $basis $basisSha
 if((Get-Item -LiteralPath $cache).Length-ne 406779992){throw 'The packaged immutable Riecoin basis is missing.'}
 # RC3:OWNER-PIPES — these protocol namespaces are checked by both peers.
 $pipe='\\.\pipe\R184-HorizonRC3-'+[Guid]::NewGuid().ToString('N');$env:ASTRA_VERIFIED_CACHE_PIPE=$pipe;$env:ASTRA_VERIFIED_CACHE_OWNER_SHA256=$basisSha
 $atlas=Join-Path $PSScriptRoot 'backend\r346-owner.exe';$atlasSha='E5ED6A650A12FA36126702DEE87B353FEC3E662CDB85820245B9A72C6FF5A91C'
 Assert-HorizonHash $atlas $atlasSha
 $atlasPipe='\\.\pipe\R346-HorizonRC3-'+[Guid]::NewGuid().ToString('N')
 $env:ASTRA_R345_OVERLAP='0';$env:ASTRA_R346_USE_ATLAS='1';$env:ASTRA_R346_ATLAS_PIPE=$atlasPipe;$env:ASTRA_R346_OWNER_SHA256=$atlasSha
 $env:ASTRA_R201_CACHE=Join-Path $env:HORIZON_RIECOIN_DATA 'base';$env:ASTRA_R209_CACHE=Join-Path $env:HORIZON_RIECOIN_DATA 'wide'
 $token=[Guid]::NewGuid().ToString('N')
 $argv=@('--live','--config',$config,'--stage-exe',$stage,'--live-state',$state,'--control-token',$token,'--positions','524288','--primorial-number','114','--primorial-offset','114023297140211','--difficulty-offset','0','--device','0','--factor-origin','0','--production-session-seconds','3600','--production-max-batches','15728640','--live-stage-limit','0','--rejected-audit-per-stage','8')
 $p=Start-Process -FilePath $backend -ArgumentList (Join-HorizonArguments $argv) -WorkingDirectory $PSScriptRoot -WindowStyle Hidden -PassThru -RedirectStandardOutput ($run+'\backend.stdout.log') -RedirectStandardError ($run+'\backend.stderr.log');[void]$p.Handle
 $lease=@{pid=$p.Id;born=[string]$p.StartTime.ToFileTimeUtc();executable=$backend;live_state=$state;control_token=$token;gpu_uuid=$device.uuid};Write-HorizonJson $leasePath $lease
 Write-HorizonJson $manifestPath @{schema='horizon-riecoin-external-attachment-v1';run_id='CONTINUOUS-R346-'+$p.Id;gpu_uuid=$device.uuid;gpu_pci=$device.pci;backend_pid=$p.Id;backend_started_utc=$p.StartTime.ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ss.fffZ');backend_executable=$backend;backend_sha256=$backendSha;stage_executable=$stage;stage_sha256=$stageSha;protocol_events=$state+'\protocol-events.jsonl';telemetry_events=$run+'\backend.stdout.log';freshness_ms=10000}
 $basisArgs=@('--serve-guarded',$cache,$pipe,[string]$p.Id,[string]$p.StartTime.ToFileTimeUtc(),'--guardian-image',$backend,'--guardian-sha256',$backendSha)
 $b=Start-Process -FilePath $basis -ArgumentList (Join-HorizonArguments $basisArgs) -WorkingDirectory $PSScriptRoot -WindowStyle Hidden -PassThru -RedirectStandardOutput ($run+'\basis.stdout.log') -RedirectStandardError ($run+'\basis.stderr.log')
 $atlasArgs=@($device.uuid,$atlasPipe,[string]$p.Id,[string]$p.StartTime.ToFileTimeUtc(),$backendSha,$stageSha,'0')
 $a=Start-Process -FilePath $atlas -ArgumentList (Join-HorizonArguments $atlasArgs) -WorkingDirectory (Split-Path $atlas -Parent) -WindowStyle Hidden -PassThru -RedirectStandardOutput ($run+'\atlas.stdout.log') -RedirectStandardError ($run+'\atlas.stderr.log')
 Write-HorizonJson ($run+'\atlas-owner.json') @{pid=$a.Id;born=[string]$a.StartTime.ToFileTimeUtc();executable=$atlas;guardian_pid=$p.Id;sha256=$atlasSha}
 if($p.WaitForExit(2000)){throw 'Riecoin exited during startup; see the private run diagnostics.'}
}catch{
 Write-HorizonJson (Join-Path $dir 'last-error.json') @{utc=[DateTime]::UtcNow.ToString('o');action=$Action;error=$_.Exception.Message}
 Write-Error $_.Exception.Message;exit 1
}finally{if($locked){$mutex.ReleaseMutex()};$mutex.Dispose()}
