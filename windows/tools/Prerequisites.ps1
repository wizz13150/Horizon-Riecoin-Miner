#requires -Version 5.1
<#
.SYNOPSIS
Detect or verify Horizon prerequisites; explicitly install/repair selected vendor runtimes.
.EXAMPLE
powershell -NoProfile -File .\tools\Prerequisites.ps1
.EXAMPLE
powershell -NoProfile -File .\tools\Prerequisites.ps1 -Action Verify
.EXAMPLE
powershell -NoProfile -File .\tools\Prerequisites.ps1 -Component VCRuntime -Action Repair -WhatIf
#>
[CmdletBinding(SupportsShouldProcess=$true,ConfirmImpact='High')]
param(
 [ValidateSet('Detect','Verify','Install','Repair')][string]$Action='Detect',
 [ValidateSet('All','Runtime','NvidiaDriver','VCRuntime','BuildTools')][string]$Component='All',
 [string]$InstallerPath='',
 [string]$ReportPath='',
 [string]$MsysRoot=$env:MSYS2_ROOT
)
$ErrorActionPreference='Stop'
$package=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$app=Join-Path $package 'app'
$driverUrl='https://www.nvidia.com/Download/index.aspx?lang=en-us'
$vcUrl='https://aka.ms/vc14/vc_redist.x64.exe'
function FileSha256([string]$Path){
 $stream=[IO.File]::OpenRead($Path);$hash=[Security.Cryptography.SHA256]::Create()
 try{return [BitConverter]::ToString($hash.ComputeHash($stream)).Replace('-','')}finally{$hash.Dispose();$stream.Dispose()}
}
function Publish($Value){
 $text=$Value|ConvertTo-Json -Depth 8
 if($ReportPath){
  $path=[IO.Path]::GetFullPath($ReportPath)
  if($path.StartsWith($package+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Store diagnostic reports outside the public package.'}
  [IO.File]::WriteAllText($path,$text,[Text.UTF8Encoding]::new($false))
 }
 Write-Output $text
}
function VerifyVendor([string]$Path,[string]$Vendor){
 if(!(Test-Path -LiteralPath $Path -PathType Leaf)){throw 'Installer file does not exist.'}
 if((Get-Item -LiteralPath $Path).Extension-ine '.exe'){throw 'Select the official Windows EXE installer.'}
 $signature=Get-AuthenticodeSignature -LiteralPath $Path
 if($signature.Status-ne 'Valid' -or !$signature.SignerCertificate -or $signature.SignerCertificate.Subject-notmatch $Vendor){throw 'Installer signature is invalid or does not match the expected vendor. Nothing was executed.'}
}
if($Action-in @('Install','Repair')){
 if($Component-eq 'VCRuntime'){
  if(!$PSCmdlet.ShouldProcess('Microsoft Visual C++ x64 runtime',($Action+' using the signed Microsoft installer; Windows may request administrator approval'))){return}
  $installer=$InstallerPath
  if(!$installer){
   $download=Join-Path ([IO.Path]::GetTempPath()) ('Horizon-Prerequisites-'+[Guid]::NewGuid().ToString('N'))
   [void][IO.Directory]::CreateDirectory($download);$installer=Join-Path $download 'vc_redist.x64.exe'
   Invoke-WebRequest -UseBasicParsing -Uri $vcUrl -OutFile $installer
  }
  VerifyVendor $installer 'O=Microsoft Corporation(?:,|$)'
  $verb=if($Action-eq 'Repair'){'/repair'}else{'/install'}
  $p=Start-Process -FilePath $installer -ArgumentList @($verb,'/passive','/norestart') -WindowStyle Hidden -Wait -PassThru
  $code=$p.ExitCode
  Publish @{component=$Component;action=$Action;installer_exit=$code;reboot_required=($code-eq 3010);success=($code-in @(0,3010));note='No automatic reboot. This does not repair missing Qt/Python/package files.'}
  if($code-notin @(0,3010)){exit 2};exit 0
 }
 if($Component-eq 'NvidiaDriver'){
  if(!$InstallerPath){Publish @{component=$Component;action_required='Select the driver for your GPU and Windows version on the official page, then pass its downloaded EXE with -InstallerPath.';official_url=$driverUrl;executed=$false};exit 2}
  if(!$PSCmdlet.ShouldProcess('NVIDIA display driver',($Action+' through the official interactive installer; no forced reboot or automatic driver removal'))){return}
  VerifyVendor $InstallerPath 'O=NVIDIA Corporation(?:,|$)'
  # Driver model/reinstall selection stays in the vendor installer, not a guessed silent switch.
  $p=Start-Process -FilePath $InstallerPath -WindowStyle Normal -Wait -PassThru
  Publish @{component=$Component;installer_exit=$p.ExitCode;note='Review the vendor result, reboot only if requested, then run Detect again.'};exit $p.ExitCode
 }
 throw 'Select VCRuntime or NvidiaDriver explicitly for Install/Repair. Bundled runtime repair means re-extracting a verified complete package; BuildTools installation is documented separately. No bulk system modification is performed.'
}
$os=[Environment]::OSVersion.Version
$arch=if($env:PROCESSOR_ARCHITEW6432){$env:PROCESSOR_ARCHITEW6432}else{$env:PROCESSOR_ARCHITECTURE}
$supportedOs=($arch-eq 'AMD64' -and $os.Major-ge 10 -and $os.Build-ge 17763)
$report=[ordered]@{schema='horizon-prerequisites-v1';action=$Action;component=$Component;os=@{version=$os.ToString();architecture=$arch;supported_baseline=$supportedOs};powershell=$PSVersionTable.PSVersion.ToString();changes_made=$false}
$runtimeOk=$true
if($Component-in @('All','Runtime') -or $Action-eq 'Verify'){
 $manifestPath=Join-Path $package 'INTEGRITY.json'
 if(!(Test-Path -LiteralPath $manifestPath)){throw 'INTEGRITY.json is missing. Extract the complete package.'}
 if((Get-Item -LiteralPath $manifestPath).Length-gt 8388608){throw 'Unexpected package manifest size.'}
 $manifest=Get-Content -LiteralPath $manifestPath -Raw|ConvertFrom-Json
 if($manifest.schema-ne 'horizon-candidate-integrity-v1' -or @($manifest.entries).Count-lt 9 -or $manifest.files-ne @($manifest.entries).Count){throw 'Invalid or incomplete package manifest.'}
 $seen=@{};foreach($entry in $manifest.entries){
  if(!$entry.path -or $seen.ContainsKey($entry.path) -or $entry.sha256-notmatch '^[a-fA-F0-9]{64}$' -or $entry.bytes-lt 0){throw 'Invalid or duplicate package manifest entry.'}
  $seen[$entry.path]=$true
 }
 $required=@('Horizon.exe','app/GapMiner-Horizon.exe','app/Qt6Core.dll','app/Qt6Gui.dll','app/Qt6Widgets.dll','app/platforms/qwindows.dll','app/python/python.exe','app/backend/astra-riecoin-r346-production.exe','app/miner/gapminer.exe')
 $entries=if($Action-eq 'Verify'){@($manifest.entries)}else{@($manifest.entries|Where-Object {$_.path-in $required})}
 if($Action-ne 'Verify' -and $entries.Count-ne $required.Count){throw 'Required runtime entries are missing from the manifest.'}
 $issues=@();$checked=0
 foreach($entry in $entries){
  $file=[IO.Path]::GetFullPath((Join-Path $package $entry.path))
  if(!$file.StartsWith($package+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Invalid manifest path scope.'}
  if(!(Test-Path -LiteralPath $file -PathType Leaf)){$issues+=@{file=$entry.path;problem='missing'}}
  elseif((Get-Item -LiteralPath $file).Length-ne $entry.bytes -or (FileSha256 $file)-ne $entry.sha256){$issues+=@{file=$entry.path;problem='content mismatch'}}
  $checked++
 }
 $runtimeOk=($issues.Count-eq 0)
 $report.runtime=@{checked=$checked;valid=$runtimeOk;issues=$issues;repair='Re-extract a complete trusted package into a new folder. Do not download individual DLLs from third-party sites.'}
}
if($Component-in @('All','NvidiaDriver')){
 . (Join-Path $app 'portable-common.ps1')
 try{
  $devices=@(Get-HorizonDevices);$supported=@()
  foreach($d in $devices){try{Assert-HorizonCudaSupport $d 'Horizon';$supported+=$d.uuid}catch{}}
  $report.gpu=@{devices=$devices;cuda_capability_passed=$supported;note='NVIDIA CUDA 8.6+ required by current GPU engines. Detection is not a full mining or memory qualification. No NVIDIA device does not prevent CPU-only use.';official_driver_page=$driverUrl}
 }catch{$report.gpu=@{detected=$false;error='NVIDIA enumeration failed. Check or reinstall the official driver and rerun detection.';official_driver_page=$driverUrl}}
}
if($Component-in @('All','VCRuntime')){
 $v=Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64' -ErrorAction SilentlyContinue
 $report.visual_cpp=@{system_installed=([bool]($v -and $v.Installed));version=if($v){$v.Version}else{$null};required_separate_install=$false;note='Required app-local DLLs are bundled. A global VC runtime installation is optional troubleshooting, not a prerequisite for every user.'}
}
if($Component-eq 'BuildTools'){
 $tools=@();foreach($name in @('cmake.exe','ninja.exe','cl.exe','nvcc.exe')){$found=Get-Command $name -ErrorAction SilentlyContinue;$tools+=@{name=$name;in_current_environment=([bool]$found)}}
 $report.build=@{commands=$tools;msys_root=$MsysRoot;cuda_path=$env:CUDA_PATH;note='Run from the documented development shell. Missing build tools do not prevent using the portable binaries.';instructions='docs/COMPILATION-WINDOWS.md'}
}
$report.ready_for_portable_runtime=($supportedOs -and $runtimeOk)
$report.note='No driver, wallet, compiler, security setting or account was modified. Package hashes detect damage, not authenticity of an untrusted manifest.'
Publish $report
if(!$supportedOs -or !$runtimeOk){exit 2}
