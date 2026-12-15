param([string]$OutDir = "E:\cl\toolchain\msvc-compat")

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repo = "E:\cl"
$msvc = 'C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025\bin\Hostx64\x64\cl.exe'
$kit = 'C:\Program Files (x86)\Windows Kits\10'
$ver = '10.0.26100.0'
$env:INCLUDE = "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025\include;$kit\Include\$ver\ucrt;$kit\Include\$ver\um;$kit\Include\$ver\shared;$kit\Include\$ver\winrt"
$env:LIB = "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025\lib\x64;$kit\Lib\$ver\ucrt\x64;$kit\Lib\$ver\um\x64"

Write-Host "== rebuild mycl =="
$src = @('main.cpp','tokenizer.cpp','formatter.cpp','driver.cpp','make.cpp','pe.cpp','seh.cpp','dbg.cpp','fuzz.cpp','x64.cpp','pegen.cpp','native.cpp','nfront.cpp','wdk.cpp','robust.cpp') |
    ForEach-Object { Join-Path $repo "src\$_" }
& $msvc /nologo /EHsc /std:c++17 /utf-8 /O2 /GL /Gy /Gw /Oi /Ot /W4 /WX /permissive- /guard:cf /sdl /D_CRT_SECURE_NO_WARNINGS /Fe:(Join-Path $repo "mycl.exe") @src /link /LTCG
if ($LASTEXITCODE -ne 0) { throw "mycl build failed" }

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$driverTools = @('cl.exe','link.exe','lib.exe','dumpbin.exe','editbin.exe',
                 'rc.exe','mt.exe','ml.exe','ml64.exe','midl.exe','bscmake.exe')
foreach ($name in $driverTools) {
    Copy-Item (Join-Path $repo "mycl.exe") (Join-Path $OutDir $name) -Force
}

Write-Host "== build C IDE =="
$ideSrc = Join-Path $repo "tools\mycl_ide.c"
$ideExe = Join-Path $repo "tools\mycl_ide.exe"
& $msvc /nologo /std:c11 /utf-8 /O2 /W4 /D_CRT_SECURE_NO_WARNINGS /Fe:$ideExe $ideSrc /link ws2_32.lib
if ($LASTEXITCODE -ne 0) { throw "C IDE build failed" }

Write-Host "== build desktop devenv =="
$devenvSrc = Join-Path $repo "tools\devenv.cpp"
$devenvExe = Join-Path $repo "tools\devenv.exe"
$devenvRc = Join-Path $repo "tools\devenv.rc"
$devenvRes = Join-Path $repo "tools\devenv.res"
$rcHost = Join-Path $kit "bin\$ver\x64\rc.exe"
& $rcHost /nologo /fo $devenvRes $devenvRc
if ($LASTEXITCODE -ne 0) { throw "desktop devenv icon resource failed" }
& $msvc /nologo /EHsc /std:c++17 /utf-8 /O2 /W4 /D_CRT_SECURE_NO_WARNINGS /Fe:$devenvExe $devenvSrc $devenvRes /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib comctl32.lib shell32.lib comdlg32.lib winhttp.lib dwmapi.lib uxtheme.lib
if ($LASTEXITCODE -ne 0) { throw "desktop devenv build failed" }

$dllTools = @('c1.dll','c1xx.dll','c2.dll','mspdb140.dll','mspdbcore.dll','mspdbcmf.dll')
foreach ($name in $dllTools) {
    $stubSrc = Join-Path $OutDir ($name + ".stub.cpp")
    $line = '#define TOOL_NAME "' + $name + '"' + [Environment]::NewLine
    Set-Content -Path $stubSrc -Value ($line + (Get-Content (Join-Path $repo "tools\toolchain_stub.cpp") -Raw)) -Encoding ascii
    & $msvc /nologo /EHsc /LD /MT /Fe:(Join-Path $OutDir $name) $stubSrc
    if ($LASTEXITCODE -ne 0) { throw "stub build failed: $name" }
    Remove-Item $stubSrc -Force
}

$msvcBin = Split-Path $msvc -Parent
$hostTools = @('cl.exe','link.exe','lib.exe','rc.exe','mt.exe','ml.exe','ml64.exe',
               'midl.exe','editbin.exe','dumpbin.exe','bscmake.exe')
$pathMap = @()
foreach ($name in $hostTools) {
    $candidate = Join-Path $msvcBin $name
    if (Test-Path $candidate) { $pathMap += ($name.Substring(0, $name.Length - 4) + "=" + $candidate) }
}
$kitBin = Join-Path $kit "bin\$ver\x64"
foreach ($name in @('rc.exe','mt.exe','midl.exe')) {
    $candidate = Join-Path $kitBin $name
    if (Test-Path $candidate) {
        $key = $name.Substring(0, $name.Length - 4)
        $existing = $pathMap | Where-Object { $_.StartsWith($key + "=") }
        if ($existing) { $pathMap = $pathMap | Where-Object { -not $_.StartsWith($key + "=") } }
        $pathMap += ($key + "=" + $candidate)
    }
}
Set-Content (Join-Path $OutDir "msvc-paths.txt") -Value $pathMap -Encoding ascii

$msvcInclude = "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025\include"
$msvcLib = "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC\14.52.37025\lib\x64"
$fullInclude = "$msvcInclude;$kit\Include\$ver\ucrt;$kit\Include\$ver\um;$kit\Include\$ver\shared;$kit\Include\$ver\winrt"
$fullLib = "$msvcLib;$kit\Lib\$ver\ucrt\x64;$kit\Lib\$ver\um\x64"
$envMap = @(
    "INCLUDE=$fullInclude",
    "LIB=$fullLib",
    "WDK_ROOT=$kit",
    "WindowsSdkDir=$kit\",
    "WindowsSdkVersion=$ver\"
)
Set-Content (Join-Path $OutDir "msvc-env.txt") -Value $envMap -Encoding ascii

$manifest = @{
    name = "mycl MSVC/WDK/KMDF compatibility toolchain"
    note = "Driver tools are mycl backend drivers selected by argv[0]. -msvc-full delegates to installed MSVC/WDK tools. DLLs are mycl compatibility stubs, not Microsoft components."
    implemented = @('cl','link','lib','dumpbin','editbin','rc','mt','ml','ml64','midl','bscmake')
    msvc_full_bridge = @('cl','link','lib','dumpbin','editbin','rc','mt','ml','ml64','midl','bscmake')
    stubs = @()
    dll_stubs = $dllTools
    wdk_headers = "mycl_wdk_shim.h plus installed Windows Kits via -msvc-full / -wdm-check"
}
$manifest | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $OutDir "manifest.json") -Encoding utf8

$readme = @'
mycl MSVC/WDK/KMDF compatibility toolchain
==========================================

This directory contains a mycl tool surface with the requested executable and
DLL names. It is NOT a redistribution or reimplementation of Microsoft Visual
C++, the Microsoft Windows SDK, or the WDK/KMDF headers.

Implemented by mycl driver dispatch:
  cl.exe       compile/link using the mycl C/C++ subset
  link.exe     link mycl .obj/.lib inputs; maps /OUT: and /SUBSYSTEM:NATIVE
  lib.exe      create a mycl static library from .obj inputs
  dumpbin.exe  PE/COFF/PDB/CodeView inspection (mycl's existing modes)
  editbin.exe  /RELEASE and /CHECKSUM map to PE checksum update

Implemented compatibility tools:
  rc.exe       .rc -> mycl RES container (manifest/rcdata/icon/bitmap subset)
  mt.exe       manifest validation, .res creation, PE manifest overlay attach
  ml.exe       mycl assembler subset (labels, db bytes, nop, ret)
  ml64.exe     same encoder as ml.exe, emits mycl x64 relocatable object
  midl.exe     minimal interface IDL -> header generation
  bscmake.exe  .sbr files -> mycl BSC container

Full MSVC/WDK mode:
  Add -msvc-full to any tool to delegate to the installed Microsoft tool
  found in toolchain/msvc-compat/msvc-paths.txt. This uses the real MSVC/WDK
  headers and libraries without redistributing them.

DLL stubs:
  c1.dll c1xx.dll c2.dll mspdb140.dll mspdbcore.dll mspdbcmf.dll
  These export mycl_tool_stub_name/version only.

Headers:
  WDM/NTDDK/NTIFS/KMDF include names are mapped to src/mycl_wdk_shim.h.
  This is a subset shim, not the full proprietary WDK/KMDF header set.
'@
Set-Content (Join-Path $OutDir "README.txt") -Value $readme -Encoding utf8

Write-Host "Toolchain written to $OutDir"

Write-Host "== stage release =="
$releaseDir = Join-Path $repo "release"
New-Item -ItemType Directory -Force -Path $releaseDir | Out-Null
foreach ($dir in @("toolchain", "tools\ide_site", "icons")) {
    Remove-Item (Join-Path $releaseDir $dir) -Recurse -Force -ErrorAction SilentlyContinue
}
foreach ($file in @("mycl.exe", "devenv.exe", "mycl_ide.exe",
                    "start_devenv.bat", "start_ide.bat", "README.md", "LICENSE")) {
    Remove-Item (Join-Path $releaseDir $file) -Force -ErrorAction SilentlyContinue
}
New-Item -ItemType Directory -Force -Path (Join-Path $releaseDir "toolchain\msvc-compat") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $releaseDir "tools\ide_site") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $releaseDir "icons") | Out-Null
Copy-Item (Join-Path $repo "mycl.exe") (Join-Path $releaseDir "mycl.exe") -Force
Copy-Item (Join-Path $repo "tools\devenv.exe") (Join-Path $releaseDir "devenv.exe") -Force
Copy-Item (Join-Path $repo "tools\mycl_ide.exe") (Join-Path $releaseDir "mycl_ide.exe") -Force
Copy-Item (Join-Path $OutDir "*") (Join-Path $releaseDir "toolchain\msvc-compat") -Recurse -Force
Copy-Item (Join-Path $repo "tools\ide_site\*") (Join-Path $releaseDir "tools\ide_site") -Recurse -Force
Copy-Item (Join-Path $repo "icons\*.ico") (Join-Path $releaseDir "icons") -Force
Copy-Item (Join-Path $repo "README.md") (Join-Path $releaseDir "README.md") -Force
Copy-Item (Join-Path $repo "LICENSE") (Join-Path $releaseDir "LICENSE") -Force
$releaseStartDevenv = "@echo off`r`ncd /d `"%~dp0`"`r`ndevenv.exe`r`n"
$releaseStartIde = "@echo off`r`ncd /d `"%~dp0`"`r`nmycl_ide.exe`r`n"
Set-Content (Join-Path $releaseDir "start_devenv.bat") -Value $releaseStartDevenv -Encoding ascii
Set-Content (Join-Path $releaseDir "start_ide.bat") -Value $releaseStartIde -Encoding ascii
Write-Host "Release staged to $releaseDir"
