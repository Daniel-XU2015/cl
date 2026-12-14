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

$dllTools = @('c1.dll','c1xx.dll','c2.dll','mspdb140.dll','mspdbcore.dll','mspdbcmf.dll')
foreach ($name in $dllTools) {
    $stubSrc = Join-Path $OutDir ($name + ".stub.cpp")
    $line = '#define TOOL_NAME "' + $name + '"' + [Environment]::NewLine
    Set-Content -Path $stubSrc -Value ($line + (Get-Content (Join-Path $repo "tools\toolchain_stub.cpp") -Raw)) -Encoding ascii
    & $msvc /nologo /EHsc /LD /MT /Fe:(Join-Path $OutDir $name) $stubSrc
    if ($LASTEXITCODE -ne 0) { throw "stub build failed: $name" }
    Remove-Item $stubSrc -Force
}

$manifest = @{
    name = "mycl MSVC/WDK/KMDF compatibility toolchain"
    note = "Driver tools are copies of mycl.exe selected by argv[0]. DLLs are mycl compatibility stubs, not Microsoft components."
    implemented = @('cl','link','lib','dumpbin','editbin')
    stubs = @('rc','mt','ml','ml64','midl','bscmake')
    dll_stubs = $dllTools
    wdk_headers = "mycl_wdk_shim.h (supported C/C++ subset only)"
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

Stub tools (print an explicit unsupported diagnostic):
  rc.exe mt.exe ml.exe ml64.exe midl.exe bscmake.exe

DLL stubs:
  c1.dll c1xx.dll c2.dll mspdb140.dll mspdbcore.dll mspdbcmf.dll
  These export mycl_tool_stub_name/version only.

Headers:
  WDM/NTDDK/NTIFS/KMDF include names are mapped to src/mycl_wdk_shim.h.
  This is a subset shim, not the full proprietary WDK/KMDF header set.
'@
Set-Content (Join-Path $OutDir "README.txt") -Value $readme -Encoding utf8

Write-Host "Toolchain written to $OutDir"
