# Concrete MSVC/WDK acceptance instance for mycl.
# Produces .exe, .dll and .sys with cl-style command lines and checks results.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root
$cc = Join-Path $root "mycl.exe"
$inc = Join-Path $PSScriptRoot "include"
$build = Join-Path $PSScriptRoot "build"
New-Item -ItemType Directory -Force -Path $build | Out-Null

$script:pass = 0
$script:fail = 0
function Ok($name, $cond) {
    if ($cond) { $script:pass++; Write-Output ("[PASS] " + $name) }
    else { $script:fail++; Write-Output ("[FAIL] " + $name) }
}
function RunCc([string[]]$argv) {
    $text = & $cc @argv 2>&1 | Out-String
    return @{ Out = $text; Code = $LASTEXITCODE }
}

Write-Output "===== mycl MSVC/WDK acceptance ====="

$exe = Join-Path $build "accept.exe"
$r = RunCc @("/nologo", "/std:c++17", "/EHsc", "/O2", "-I", $inc,
             (Join-Path $PSScriptRoot "src\main.cpp"),
             "/link", "/subsystem:console", ("/out:" + $exe))
Ok ".exe builds with cl-style command" ((Test-Path $exe) -and ($r.Code -eq 0) -and ($r.Out -match "linked"))
if (Test-Path $exe) {
    & $exe
    Ok ".exe runs with expected exit code" ($LASTEXITCODE -eq 0)
}

$dll = Join-Path $build "accept.dll"
$r = RunCc @("/nologo", "/std:c++17", "/EHsc", "/LD", "-I", $inc,
             (Join-Path $PSScriptRoot "src\addon.cpp"), ("/Fe:" + $dll))
$dllOk = (Test-Path $dll) -and ($r.Code -eq 0)
if ($dllOk) {
    $bytes = [System.IO.File]::ReadAllBytes($dll)
    $dllOk = ($bytes.Length -gt 128) -and ($bytes[0] -eq 0x4D) -and ($bytes[1] -eq 0x5A)
}
Ok ".dll builds with cl-style command" $dllOk

$sys = Join-Path $build "accept.sys"
$r = RunCc @("/nologo", "/kernel", "/W4", "/WX", "/GS", "/EHa", "-I", $inc,
             (Join-Path $PSScriptRoot "src\driver.c"),
             "/link", "/subsystem:native", "/entry:DriverEntry", ("/out:" + $sys))
Ok ".sys builds with cl-style command" ((Test-Path $sys) -and ($r.Code -eq 0) -and ($r.Out -match "linked"))

if (Test-Path $sys) {
    $k = RunCc @("-k", $sys)
    Ok ".sys COMPLIANT" ($k.Out -match "COMPLIANT")
    $d = RunCc @("-dumpbin", "-all", $sys)
    Ok "-dumpbin -all .sys" (($d.Out -match "COMPLIANT") -and ($d.Out -match "UNSIGNED"))
    $pe = & python (Join-Path $root "pe_inspect.py") $sys 2>&1 | Out-String
    Ok "DbgPrint imported from ntoskrnl.exe" (($pe -match "ntoskrnl.exe") -and ($pe -match "DbgPrint"))
}

Write-Output ("===== RESULT pass=" + $script:pass + " fail=" + $script:fail + " =====")
if ($script:fail -gt 0) { exit 1 }
exit 0
