param(
    [string]$MsysRoot='C:\msys64',
    [ValidateSet('mingw64','ucrt64')][string]$Environment='mingw64',
    [string]$ClangCompiler='',
    [string]$BuildDirectory=(Join-Path $PSScriptRoot 'build-windows')
)
$ErrorActionPreference='Stop'
$bin=Join-Path $MsysRoot ($Environment+'\bin')
$compiler=Join-Path $bin 'g++.exe'
$unix=Join-Path $MsysRoot 'usr\bin'
if(!$ClangCompiler){$ClangCompiler=Join-Path $bin 'clang++.exe'}
foreach($tool in @($compiler,$ClangCompiler,(Join-Path $unix 'm4.exe'),(Join-Path $unix 'sed.exe'))){
    if(!(Test-Path -LiteralPath $tool)){throw "Required build tool missing: $tool"}
}
$out=[IO.Path]::GetFullPath($BuildDirectory)
[void][IO.Directory]::CreateDirectory($out)
$previousPath=$env:PATH
$env:PATH=$bin+';'+(Split-Path -Parent $ClangCompiler)+';'+$unix+';'+$previousPath
function Run([string]$Tool,[string[]]$Arguments){
    & $Tool @Arguments
    if($LASTEXITCODE -ne 0){throw "Build tool failed: $Tool ($LASTEXITCODE)"}
}
function GeneratedText([string]$Tool,[string[]]$Arguments,[string]$Destination){
    $lines=& $Tool @Arguments
    if($LASTEXITCODE -ne 0){throw "Assembly generation failed: $Tool"}
    [IO.File]::WriteAllLines($Destination,[string[]]$lines,[Text.Encoding]::ASCII)
}
try {
    # A generic baseline and separately admitted ISA operators share one engine.
    # Link garbage collection excludes unused diagnostic entry points.
    $flags=@('-std=c++17','-O3','-DNDEBUG','-DNOMINMAX','-fno-pie','-march=x86-64',
        '-mtune=generic','-ffunction-sections','-fdata-sections','-MMD',
        '-DHORIZON_EXTERNAL_IFMA',('-I'+$PSScriptRoot),('-I'+$PSScriptRoot+'\third_party'))
    $objects=@()
    foreach($name in @('main','Stella','StratumClient','GBTClient','Client','API','tools')){
        $obj=Join-Path $out ($name+'.o')
        $extra=if($name-eq'main'){@('-DversionShort="2507"','-DversionString="Horizon-RC7-CPU"')}else{@()}
        Run $compiler ($flags+$extra+@('-c',(Join-Path $PSScriptRoot ($name+'.cpp')),'-o',$obj))
        $objects+=$obj
    }
    # Clang compiles only the C-callable IFMA bridge. Its C++ headers and ABI
    # must match the GCC baseline, not a different compiler installation.
    $version=(& $compiler -dumpfullversion).Trim()
    $headers=Join-Path $MsysRoot ($Environment+'\include\c++\'+$version)
    $bridge=Join-Path $out 'native_ifma_bridge.o'
    $clangFlags=@(('--sysroot='+(Join-Path $MsysRoot $Environment).Replace('\','/')),
        '-nostdinc++','-isystem',$headers,'-isystem',(Join-Path $headers 'x86_64-w64-mingw32'),
        '-isystem',(Join-Path $headers 'backward'))
    Run $ClangCompiler ($clangFlags+$flags+@('-c',(Join-Path $PSScriptRoot 'native_ifma_bridge.cpp'),'-o',$bridge))
    $objects+=$bridge
    # Generate all Windows assembly from the distributed source. No historical
    # build object, external worktree, or second CPU executor is imported.
    $scalar=Join-Path $out 'mod_1_4_win.s'
    GeneratedText (Join-Path $unix 'm4.exe') @((Join-Path $PSScriptRoot 'external\mod_1_4_win.asm')) $scalar
    Run $compiler @('-c',$scalar,'-o',(Join-Path $out 'mod_1_4_win.o'))
    $objects+=Join-Path $out 'mod_1_4_win.o'
    foreach($binding in @(@('mod_1_2_avx','rie_mod_1s_2p_4times'),@('mod_1_2_avx2','rie_mod_1s_2p_8times'),
                          @('primetest','fermat_test'),@('primetest512','fermat_test512'))){
        $name=$binding[0];$assembly=Join-Path $out ($name+'-windows.s')
        if($name.StartsWith('mod_')){
            $converted=Join-Path $out ($name+'-windows.asm')
            # Both vector widths use the same argument-conversion expression.
            GeneratedText (Join-Path $unix 'sed.exe') @('-f',(Join-Path $PSScriptRoot 'external\mod_1_2_avx_win.sed'),(Join-Path $PSScriptRoot ('external\'+$name+'.asm'))) $converted
            GeneratedText (Join-Path $unix 'm4.exe') @($converted) $assembly
        }else{
            GeneratedText (Join-Path $unix 'sed.exe') @('-f',(Join-Path $PSScriptRoot 'ispc\primetest_win.sed'),(Join-Path $PSScriptRoot ('ispc\'+$name+'.s'))) $assembly
        }
        $raw=Join-Path $out ($name+'-raw.o');$guarded=Join-Path $out ($name+'-unchecked.o')
        Run $compiler @('-c',$assembly,'-o',$raw)
        Run (Join-Path $bin 'objcopy.exe') @('--redefine-sym',($binding[1]+'=horizon_unchecked_'+$binding[1]),$raw,$guarded)
        $objects+=$guarded
    }
    foreach($entry in @(@('ispc\fermat.cpp','fermat'),@('external\win64_presieve_abi.S','win64_presieve_abi'))){
        $obj=Join-Path $out ($entry[1]+'.o')
        Run $compiler ($flags+@('-c',(Join-Path $PSScriptRoot $entry[0]),'-o',$obj))
        $objects+=$obj
    }
    $exe=Join-Path $out 'horizon-riecoin-cpu.exe'
    Run $compiler (@('-no-pie','-Wl,--gc-sections','-o',$exe)+$objects+@('-pthread','-lcurl','-lgmpxx','-lgmp','-lws2_32','-lbcrypt','-Wl,--image-base,0x10000000'))
    Write-Host '🟩 END single native Riecoin CPU source build'
    Get-FileHash -Algorithm SHA256 -LiteralPath $exe
}finally{$env:PATH=$previousPath}
