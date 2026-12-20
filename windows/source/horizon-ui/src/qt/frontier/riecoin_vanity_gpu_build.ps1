param(
    [Parameter(Mandatory=$true)][string]$Nvcc,
    [Parameter(Mandatory=$true)][string]$HostCompilerDirectory,
    [Parameter(Mandatory=$true)][string]$CMake,
    [Parameter(Mandatory=$true)][string]$OutputImage
)
$ErrorActionPreference = 'Stop'
# Offline compilation only: no nvidia-smi, driver initialization or GPU launch.
# CUDA 13.3+ supports the installed MSVC18 toolchain. Native images avoid a PTX
# JIT requirement on the listed architectures; future devices use the PTX image.
$env:PATH = $HostCompilerDirectory + ';' + $env:PATH
$compileArgs = @('--fatbin','--std=c++17')
foreach ($architecture in @('75','80','86','89','90','100','120')) {
    $compileArgs += "-gencode=arch=compute_$architecture,code=sm_$architecture"
}
$compileArgs += @('-gencode=arch=compute_75,code=compute_75','-o',$OutputImage,
    (Join-Path $PSScriptRoot 'riecoin_vanity_gpu_kernel.cu'))
& $Nvcc @compileArgs
if ($LASTEXITCODE -ne 0) { throw 'CUDA vanity offline compilation failed.' }
& $CMake "-DIMAGE=$OutputImage" "-DSOURCE=$PSScriptRoot" -P (Join-Path $PSScriptRoot 'riecoin_vanity_gpu_stamp.cmake')
if ($LASTEXITCODE -ne 0) { throw 'CUDA vanity image metadata failed.' }
