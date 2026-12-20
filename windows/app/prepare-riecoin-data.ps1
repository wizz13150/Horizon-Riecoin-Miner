# Restore authenticated transport data in private writable storage. No network.
function Initialize-HorizonRiecoinData([string]$PreparedCache='') {
 $root=Join-Path (Get-HorizonData) 'immutable-r346'
 $manifest=Read-HorizonJson (Join-Path $PSScriptRoot 'riecoin-data-manifest.json')
 if($manifest.schema-ne'horizon-lossless-data-v1'-or @($manifest.files).Count-ne 8){throw 'Invalid immutable-data manifest'}
 $codec=Join-Path $PSScriptRoot 'table-codec.exe'
 $generator=Join-Path $PSScriptRoot 'data-generator.exe';Assert-HorizonHash $generator $manifest.generator_sha256
 if($PreparedCache){Assert-HorizonHash $codec $manifest.codec_sha256}
 $mutex=[Threading.Mutex]::new($false,'Local\HorizonRC3-ImmutableR346');$locked=$false
 try {
  try{$locked=$mutex.WaitOne(300000)}catch [Threading.AbandonedMutexException]{$locked=$true}
  if(!$locked){throw 'Another table preparation is still running'}
  [void][IO.Directory]::CreateDirectory($root)
  $oldCancel=Join-Path $root 'cancel.request';if(Test-Path -LiteralPath $oldCancel){Remove-Item -LiteralPath $oldCancel}
  $index=0
  foreach($f in $manifest.files){
   $index++
   $target=[IO.Path]::GetFullPath((Join-Path $root $f.path))
   if(!$target.StartsWith(([IO.Path]::GetFullPath($root)+'\'),[StringComparison]::OrdinalIgnoreCase)){throw 'Table path escapes private storage'}
   if([IO.Path]::GetFileName($f.packed)-cne$f.packed){throw 'Invalid packed filename'}
   if($f.raw_bytes-lt 1-or$f.raw_bytes-gt536870912){throw 'Invalid table size'}
   if(Test-Path -LiteralPath $target){
    if((Get-Item -LiteralPath $target).Length-eq$f.raw_bytes-and (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash-eq$f.raw_sha256){continue}
   }
   $packed=if($PreparedCache){Join-Path $PreparedCache $f.packed}else{''}
   if($packed){Assert-HorizonHash $packed $f.packed_sha256}
   [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
   $temp=$target+'.'+[Guid]::NewGuid().ToString('N')+'.tmp'
   try {
    $phaseFile=Join-Path $root 'preparation.json'
    $phase=@{schema='horizon-riecoin-data-preparation-v1';file=[IO.Path]::GetFileName($target);index=$index;total=8;phase='GENERATING';utc=[DateTime]::UtcNow.ToString('o')}
    Write-HorizonJson $phaseFile $phase
    Write-Host ('HORIZON_DATA_PROGRESS '+($phase|ConvertTo-Json -Compress))
    $cancel=$temp+'.cancel';$log=$temp+'.log';$err=$temp+'.err'
    if($packed){$program=$codec;$argsNow=@('unpack',$packed,$temp)}
    elseif($f.path.EndsWith('.rcpi')){$program=$generator;$argsNow=@('basis','1000000000','114',$temp,$cancel)}
    else {
     if([IO.Path]::GetFileName($f.path)-notmatch '^(delta4b-)?band-(\d+)-(\d+)\.u32$'){throw 'Unexpected band filename'}
     $offset=if($Matches[1]){'4000000000'}else{'0'}
     $program=$generator;$argsNow=@('band',$Matches[2],$Matches[3],$offset,$temp,$cancel)
    }
    $env:HORIZON_PREPARE_GUARDIAN_PID=[string]$PID
    $child=Start-Process -FilePath $program -ArgumentList (Join-HorizonArguments $argsNow) -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $err
    [void]$child.Handle
    while(!$child.WaitForExit(250)){
     if(Test-Path -LiteralPath (Join-Path $root 'cancel.request')){[IO.File]::WriteAllText($cancel,'cancel')}
    }
    if($child.ExitCode-ne0){throw 'Riecoin preparation interrupted or failed. Validated files are kept; retry to resume.'}
    if((Get-Item -LiteralPath $temp).Length-ne$f.raw_bytes){throw 'Immutable table length mismatch'}
    Assert-HorizonHash $temp $f.raw_sha256
    if(Test-Path -LiteralPath $target){[IO.File]::Replace($temp,$target,($target+'.replaced-'+[Guid]::NewGuid().ToString('N')),$true)}else{[IO.File]::Move($temp,$target)}
   } finally {
    foreach($owned in @($temp,($temp+'.cancel'),($temp+'.log'),($temp+'.err'))){if(Test-Path -LiteralPath $owned){Remove-Item -LiteralPath $owned}}
   }
  }
  # Stage and dependencies are copied byte-for-byte, never patched in place.
  foreach($name in @('astra-riecoin-r346-production.exe','libgmp-10.dll','vcruntime140.dll','vcruntime140_1.dll','msvcp140.dll')){
   $src=Join-Path $PSScriptRoot ('backend\'+$name);$dst=Join-Path $root ('backend\'+$name)
   $pin=(Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash
   if(!(Test-Path -LiteralPath $dst)-or(Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash-ne$pin){Copy-Item -LiteralPath $src -Destination $dst -Force}
   Assert-HorizonHash $dst $pin
  }
  Write-HorizonJson (Join-Path $root 'preparation.json') @{schema='horizon-riecoin-data-preparation-v1';phase='READY';utc=[DateTime]::UtcNow.ToString('o');files=8}
  return $root
 }finally{if($locked){$mutex.ReleaseMutex()};$mutex.Dispose()}
}
