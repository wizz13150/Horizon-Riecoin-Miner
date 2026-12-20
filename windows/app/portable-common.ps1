Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
function Read-HorizonJson([string]$Path,[long]$Limit=262144){
 $f=Get-Item -LiteralPath $Path;if($f.Length-le 0-or $f.Length-gt $Limit){throw 'Invalid configuration size'}
 return Get-Content -LiteralPath $Path -Raw|ConvertFrom-Json
}
function Write-HorizonJson([string]$Path,$Value){
 [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($Path))
 $tmp=$Path+'.'+[Guid]::NewGuid().ToString('N')+'.tmp'
 [IO.File]::WriteAllText($tmp,($Value|ConvertTo-Json -Depth 12),[Text.UTF8Encoding]::new($false))
 if(Test-Path -LiteralPath $Path){[IO.File]::Replace($tmp,$Path,($Path+'.previous'),$true)}else{[IO.File]::Move($tmp,$Path)}
}
function Get-HorizonDevices {
 $smi=Get-Command nvidia-smi.exe -ErrorAction SilentlyContinue
 $smiPath=if($smi){$smi.Source}else{$null}
 if(!$smiPath){
  # The portable launch intentionally strips development tools from PATH.
  # NVIDIA also installs nvidia-smi outside PATH on some driver versions.
  foreach($candidate in @((Join-Path $env:SystemRoot 'System32\nvidia-smi.exe'),(Join-Path ${env:ProgramW6432} 'NVIDIA Corporation\NVSMI\nvidia-smi.exe'))){
   if(Test-Path -LiteralPath $candidate -PathType Leaf){$smiPath=$candidate;break}
  }
 }
 if(!$smiPath){return @()}
 $lines=& $smiPath --query-gpu=uuid,pci.bus_id,name,compute_cap,memory.total --format=csv,noheader,nounits 2>$null
 if($LASTEXITCODE-ne 0){throw 'NVIDIA driver cannot enumerate CUDA devices; update or repair the driver.'}
 $result=@();foreach($line in $lines){$f=@($line -split ','|ForEach-Object {$_.Trim()});if($f.Count-ne 5-or $f[0]-notmatch '^GPU-[0-9a-fA-F-]{36}$'){throw 'Malformed GPU inventory'}
  $result+= [pscustomobject]@{uuid=$f[0];pci=$f[1];name=$f[2];compute=$f[3];memory_mb=[int]$f[4];kind='GPU'}
 };return $result
}
function Assert-HorizonGpuUuid([string]$Uuid){
 if($Uuid-notmatch '^GPU-[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$'){throw 'Invalid GPU identity'}
}
function Assert-HorizonCudaSupport($Device,[string]$Engine){
 $cap=0.0
 if(![double]::TryParse([string]$Device.compute,[Globalization.NumberStyles]::AllowDecimalPoint,[Globalization.CultureInfo]::InvariantCulture,[ref]$cap)-or [double]::IsNaN($cap)-or [double]::IsInfinity($cap)-or $cap-lt 8.6){
  throw ($Engine+' in this RC requires NVIDIA CUDA compute capability 8.6 or newer. This is a hardware requirement, not a device-index setting.')
 }
}
function Get-HorizonData {
 $p=[Environment]::GetEnvironmentVariable('HORIZON_RELEASE_DATA')
 if(!$p){$p=Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'GapMiner Horizon RC3'}
 [void][IO.Directory]::CreateDirectory($p);return [IO.Path]::GetFullPath($p)
}
function Get-HorizonGpu([string]$Uuid){
 Assert-HorizonGpuUuid $Uuid
 $found=@(Get-HorizonDevices|Where-Object {$_.uuid-ieq $Uuid})
 if($found.Count-ne 1){throw 'Selected GPU is missing or ambiguous. Refresh the hardware selection.'}
 return $found[0]
}
function Assert-HorizonHash([string]$Path,[string]$Sha){if((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash-ine $Sha){throw ('Binary integrity mismatch: '+[IO.Path]::GetFileName($Path))}}
function Join-HorizonArguments([string[]]$Values){
 foreach($value in $Values){if($null-ne $value-and $value.IndexOf([char]0)-ge 0){throw 'A Windows process argument cannot contain NUL'}}
 return (($Values|ForEach-Object {'"'+($_ -replace '(\\*)"','$1$1\"' -replace '(\\+)$','$1$1')+'"'}) -join ' ')
}
function Get-HorizonOwner($Lease){
 if(!$Lease){return $null}
 $p=Get-Process -Id ([int]$Lease.pid) -ErrorAction SilentlyContinue
 if(!$p){return $null}
 if($p.Path-ine $Lease.executable-or [string]$p.StartTime.ToFileTimeUtc()-cne [string]$Lease.born){throw 'Process identity changed; no action was taken.'}
 return $p
}
