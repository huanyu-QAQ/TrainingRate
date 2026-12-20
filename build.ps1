param(
    [string]$ViseSdkInclude = "",
    [switch]$SkipTests,
    [switch]$SkipVise
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path $root 'src'
$tests = Join-Path $root 'tests'
$build = Join-Path $root 'build'
$dist = Join-Path $root 'dist'
$distVise = Join-Path $dist 'vise'
$distNative = Join-Path $dist 'vodka-native'
$vendor = Join-Path $root 'vendor\vicehook'
New-Item -ItemType Directory -Force $build, $dist, $distVise, $distNative | Out-Null

if (-not $ViseSdkInclude) {
    foreach ($candidate in @(
            (Join-Path $root '..\VISE\sdk\include'),
            (Join-Path $root '..\..\VISE\sdk\include'),
            (Join-Path $root 'sdk\include')
        )) {
        if (Test-Path (Join-Path $candidate 'vise.hpp')) {
            $ViseSdkInclude = (Resolve-Path $candidate).Path
            break
        }
    }
}

$cl = Get-Command cl.exe -ErrorAction SilentlyContinue
if (-not $cl) {
    $vcvarsCandidates = @(
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'),
        (Join-Path ${env:ProgramFiles} 'Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'),
        (Join-Path ${env:ProgramFiles} 'Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'),
        (Join-Path ${env:ProgramFiles} 'Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat')
    )
    $vcvars = $vcvarsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $vcvars) {
        throw 'cl.exe not on PATH and vcvars64.bat not found. Run this from an x64 Native Tools Command Prompt, or put vcvars64.bat on PATH.'
    }
    $tmp = Join-Path $env:TEMP 'training-rate-vcvars.txt'
    cmd /c "call `"$vcvars`" >nul && set > `"$tmp`""
    Get-Content $tmp | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
    Remove-Item $tmp -ErrorAction SilentlyContinue
    $cl = Get-Command cl.exe -ErrorAction SilentlyContinue
    if (-not $cl) { throw 'cl.exe still not available after loading vcvars64.bat.' }
}

if (-not $SkipTests) {
    & $cl.Source /nologo /std:c++20 /EHsc /O2 /W4 /utf-8 /I $src `
        (Join-Path $tests 'test_core.cpp') `
        /Fo"$build\test_core.obj" /Fe"$build\test_core.exe"
    if ($LASTEXITCODE -ne 0) { throw 'test_core build failed' }
    & "$build\test_core.exe"
    if ($LASTEXITCODE -ne 0) { throw 'test_core failed' }
}

# ---------------------------------------------------------------------------
# VODKA native mod: ViceHook-based .asi (D:\vodka\mods\ViceHook.dll + .asi)
# Statically linked CRT (/MT) so it needs no VC++ redistributable.
# ---------------------------------------------------------------------------
$viceHookDef = Join-Path $vendor 'ViceHook.def'
$viceHookLib = Join-Path $vendor 'ViceHook.lib'
if (-not (Test-Path $viceHookLib)) {
    $lib = Get-Command lib.exe -ErrorAction SilentlyContinue
    if (-not $lib) { throw 'lib.exe not found (needed to build ViceHook.lib from ViceHook.def).' }
    & $lib.Source /nologo "/def:$viceHookDef" "/out:$viceHookLib" /machine:x64
    if ($LASTEXITCODE -ne 0) { throw 'ViceHook.lib generation failed' }
}
& $cl.Source /nologo /std:c++20 /EHsc /O2 /W4 /utf-8 /MT /LD `
    /I $src /I (Join-Path $vendor 'inc') ((Join-Path $src 'vodka_native.cpp')) `
    /Fo"$build\vodka_native.obj" /Fe"$build\TrainingRate_vodka.asi" `
    /link /LIBPATH:$vendor ViceHook.lib
if ($LASTEXITCODE -ne 0) { throw 'VODKA native plugin build failed' }

Copy-Item -Force (Join-Path $build 'TrainingRate_vodka.asi') (Join-Path $distNative 'TrainingRate.asi')
Copy-Item -Force (Join-Path $root 'TrainingRate.ini') (Join-Path $distNative 'TrainingRate.ini')
Copy-Item -Force (Join-Path $vendor 'bin\ViceHook.dll') (Join-Path $distNative 'ViceHook.dll')
Copy-Item -Force (Join-Path $vendor 'LICENSE') (Join-Path $distNative 'ViceHook-LICENSE.txt')
Copy-Item -Force (Join-Path $vendor 'NOTICE.md') (Join-Path $distNative 'ViceHook-NOTICE.md')
$nativeHash = (Get-FileHash (Join-Path $distNative 'TrainingRate.asi') -Algorithm SHA256).Hash.ToLower()
Set-Content -Path (Join-Path $distNative 'TrainingRate.asi.sha256') -Value $nativeHash -Encoding ascii
Write-Output "Built $distNative\TrainingRate.asi (SHA-256 $nativeHash)"

# ---------------------------------------------------------------------------
# VISE plugin variant (optional): dist\vise\TrainingRate.asi + TrainingRate.vmod
# ---------------------------------------------------------------------------
if (-not $SkipVise -and $ViseSdkInclude -and (Test-Path (Join-Path $ViseSdkInclude 'vise.hpp'))) {
    & $cl.Source /nologo /std:c++20 /EHsc /O2 /W4 /utf-8 /MT /LD `
        /I $ViseSdkInclude /I $src ((Join-Path $src 'plugin.cpp')) `
        /Fo"$build\plugin.obj" /Fe"$build\TrainingRate_vise.asi"
    if ($LASTEXITCODE -ne 0) { throw 'VISE plugin build failed' }

    Copy-Item -Force (Join-Path $build 'TrainingRate_vise.asi') (Join-Path $distVise 'TrainingRate.asi')
    Copy-Item -Force (Join-Path $root 'TrainingRate.ini') (Join-Path $distVise 'TrainingRate.ini')
    $viseHash = (Get-FileHash (Join-Path $distVise 'TrainingRate.asi') -Algorithm SHA256).Hash.ToLower()
    Set-Content -Path (Join-Path $distVise 'TrainingRate.asi.sha256') -Value $viseHash -Encoding ascii

    $vmodSource = Join-Path $root 'vmod_src'
    New-Item -ItemType Directory -Force (Join-Path $vmodSource 'plugins') | Out-Null
    Copy-Item -Force (Join-Path $distVise 'TrainingRate.asi') (Join-Path $vmodSource 'plugins\TrainingRate.asi')
    Copy-Item -Force (Join-Path $distVise 'TrainingRate.ini') (Join-Path $vmodSource 'plugins\TrainingRate.ini')
    Write-Output "Built $distVise\TrainingRate.asi (SHA-256 $viseHash)"
}
elseif (-not $SkipVise) {
    Write-Warning 'VISE SDK headers not found; skipped the optional VISE variant (pass -ViseSdkInclude <VISE/sdk/include>).'
}
