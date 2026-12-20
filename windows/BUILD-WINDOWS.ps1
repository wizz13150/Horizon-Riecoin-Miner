param(
 [ValidateSet('ui','launcher','riecoin-cpu','riecoin-network','riecoin-gpu','riecoin-gpu-rc7')][string]$Component='ui',
 [string]$MsysRoot=$env:MSYS2_ROOT,
 [string]$CudaCompiler='',
 [string]$GmpRoot='',
 [string]$CudaArchitectures='86',
 [ValidateRange(1,64)][int]$Jobs=4
)
$ErrorActionPreference='Stop'
$source=Join-Path $PSScriptRoot 'source'
$out=Join-Path $PSScriptRoot ('build\'+$Component)
if(!$MsysRoot){$MsysRoot='C:\msys64'}
$bin=Join-Path $MsysRoot 'ucrt64\bin'
function Run([string]$Tool,[string[]]$Arguments){ & $Tool @Arguments; if($LASTEXITCODE-ne 0){throw "$Tool failed ($LASTEXITCODE)"} }
if($Component-in @('ui','launcher','riecoin-cpu','riecoin-network')){
 if(!(Test-Path (Join-Path $bin 'g++.exe'))){throw 'Install MSYS2 UCRT64 development dependencies from docs/COMPILATION-WINDOWS.md or supply -MsysRoot.'}
 $env:PATH=$bin+';'+$env:PATH
 if($Component-eq 'riecoin-cpu'){
  & (Join-Path $source 'riecoin-cpu-native-ifma\build-windows.ps1') -MsysRoot $MsysRoot -Environment 'ucrt64' -BuildDirectory $out
  if(!$?){throw 'Native CPU build failed'}
  exit
 }
 if($Component-eq 'launcher'){
  [void][IO.Directory]::CreateDirectory($out)
  Run (Join-Path $bin 'windres.exe') @('-I',(Join-Path $source 'horizon-ui\share\pixmaps'),(Join-Path $source 'launcher\horizon-launcher.rc'),'-o',(Join-Path $out 'horizon-launcher-res.o'))
  Run (Join-Path $bin 'g++.exe') @('-std=c++17','-O2','-municode','-mwindows','-static','-static-libgcc','-static-libstdc++',(Join-Path $source 'launcher\horizon-launcher.cpp'),(Join-Path $out 'horizon-launcher-res.o'),'-o',(Join-Path $out 'Horizon.exe'))
  exit
 }
 $project=if($Component-eq 'ui'){Join-Path $source 'horizon-ui\src\qt\frontier'}else{Join-Path $source 'riecoin-network-backend-silver\src\network'}
 $args=@('-S',$project,'-B',$out,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release')
 if($Component-eq 'riecoin-network'){$args+=@(('-DRIECOIN_UCRT_INCLUDE='+$MsysRoot+'/ucrt64/include'),('-DRIECOIN_UCRT_LIBRARY='+$MsysRoot+'/ucrt64/lib'))}
 Run (Join-Path $bin 'cmake.exe') $args
 $buildArgs=@('--build',$out,'--parallel',[string]$Jobs)
 Run (Join-Path $bin 'cmake.exe') $buildArgs
 Run (Join-Path $bin 'ctest.exe') @('--test-dir',$out,'--output-on-failure','--parallel',[string]$Jobs)
 exit
}
if(!$CudaCompiler -and $env:CUDA_PATH){$CudaCompiler=Join-Path $env:CUDA_PATH 'bin\nvcc.exe'}
if(!$CudaCompiler -or !(Test-Path -LiteralPath $CudaCompiler)){throw 'Supply -CudaCompiler pointing to nvcc.exe, or install a CUDA Toolkit exposing CUDA_PATH.'}
$CudaCompiler=[IO.Path]::GetFullPath($CudaCompiler).Replace('\','/')
if(!(Get-Command cl.exe -ErrorAction SilentlyContinue)){throw 'Run from the x64 Native Tools command prompt for Visual Studio 2022 (C++ tools installed). CUDA requires MSVC, not MinGW.'}
if($Component-eq 'riecoin-gpu-rc7'){
 $project=Join-Path $source 'riecoin-silver-r346'
 $args=@('-S',$project,'-B',$out,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',('-DCMAKE_CUDA_COMPILER='+$CudaCompiler),('-DCMAKE_CUDA_ARCHITECTURES='+$CudaArchitectures))
 if($GmpRoot){$args+=('-DGMP_ROOT='+$GmpRoot)}
 Run 'cmake' $args
 Run 'cmake' (@('--build',$out,'--parallel',[string]$Jobs,'--target','riecoin-r346','r346-owner'))
 Write-Host 'Build finished. Newly built binaries remain in build; the packaged miners were not replaced.'
 exit
}
# RC9 engine (riecoin-gpu-a21bk) with the options of the shipped binary: primesieve 12.16 and GMP from
# source/third_party, static MSVC runtime, compute capability 8.6.
$ps=Join-Path $source 'third_party\primesieve-src-v12.16'
$psOut=Join-Path $PSScriptRoot 'build\primesieve-msvc'
Run 'cmake' @('-S',$ps,'-B',$psOut,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DBUILD_SHARED_LIBS=OFF','-DBUILD_STATIC_LIBS=ON','-DBUILD_PRIMESIEVE=OFF','-DBUILD_TESTS=OFF','-DCMAKE_POLICY_DEFAULT_CMP0091=NEW','-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded')
Run 'cmake' @('--build',$psOut,'--parallel',[string]$Jobs)
$psLib=Get-ChildItem -LiteralPath $psOut -Recurse -Filter '*.lib' | Where-Object { $_.Name -like 'primesieve*' } | Select-Object -First 1
if(!$psLib){throw 'primesieve static library not found after its build.'}
if(!$GmpRoot){$GmpRoot=Join-Path $source 'third_party\gmp'}
$project=Join-Path $source 'riecoin-gpu-a21bk'
$args=@('-S',$project,'-B',$out,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',('-DCMAKE_CUDA_COMPILER='+$CudaCompiler),
 ('-DCMAKE_CUDA_ARCHITECTURES='+$CudaArchitectures),'-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded','-DCMAKE_POLICY_DEFAULT_CMP0141=NEW',
 '-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded','-DCMAKE_TRY_COMPILE_CONFIGURATION=Release',('-DGMP_ROOT='+$GmpRoot.Replace('\','/')),
 ('-DR168_PRIMESIEVE_INCLUDE='+(Join-Path $ps 'include').Replace('\','/')),('-DR168_PRIMESIEVE_LIBRARY='+$psLib.FullName.Replace('\','/')),
 '-DR322_BUILD_CUDA=ON','-DR60_CONTINUOUS_LAB=ON','-DR100_BANK_DEPENDENCIES_LAB=ON','-DR101_PACKET_Q0_LAB=ON','-DR103_OBSERVER_BOUNDARY_LAB=ON',
 '-DR61_NATIVE_ALL7_BASE=ON','-DR62_ALL7_DEEP_LAB=ON','-DR64_CYCLIC_ORDERED_LAB=OFF','-DR104_PREFIX_CARRIER_LAB=OFF','-DR347_WIDTH_LAB=ON',
 '-DM157_NATIVE_TRACE_CAPABLE=ON','-DM188_OPTIONAL_DEPTH1B_LAB=OFF','-DCLAUDE_CUPTI_FULL=OFF')
Run 'cmake' $args
Run 'cmake' @('--build',$out,'--parallel',[string]$Jobs,'--target','riecoin-r346')
Write-Host ('Build finished: '+(Join-Path $out 'riecoin-r346.exe')+'. The packaged engine was not replaced; its SHA-256 is pinned by the interface.')
