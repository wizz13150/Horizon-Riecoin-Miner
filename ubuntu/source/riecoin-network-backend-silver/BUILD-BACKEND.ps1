param([string] $ToolchainRoot = 'C:\Gapcoin\toolchain\msys64\ucrt64')
$ErrorActionPreference = 'Stop'
$cmake = Join-Path $ToolchainRoot 'bin\cmake.exe'
$ninja = Join-Path $ToolchainRoot 'bin\ninja.exe'
$compiler = Join-Path $ToolchainRoot 'bin\g++.exe'
foreach ($path in @($cmake,$ninja,$compiler,
        (Join-Path $ToolchainRoot 'include\boost\json.hpp'),
        (Join-Path $ToolchainRoot 'lib\libboost_json-mt.a'),
        (Join-Path $ToolchainRoot 'lib\libgmp.a'))) {
    if (-not (Test-Path -LiteralPath $path)) { throw "Missing prerequisite: $path" }
}
$env:PATH = (Join-Path $ToolchainRoot 'bin') + ';' + $env:PATH
$build = Join-Path $PSScriptRoot 'built'
& $cmake -S (Join-Path $PSScriptRoot 'src\network') -B $build -G Ninja `
    "-DCMAKE_MAKE_PROGRAM=$($ninja.Replace('\','/'))" `
    "-DCMAKE_CXX_COMPILER=$($compiler.Replace('\','/'))" `
    "-DRIECOIN_UCRT_INCLUDE=$((Join-Path $ToolchainRoot 'include').Replace('\','/'))" `
    "-DRIECOIN_UCRT_LIBRARY=$((Join-Path $ToolchainRoot 'lib').Replace('\','/'))"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cmake --build $build --target riecoin-network-backend --parallel
exit $LASTEXITCODE

