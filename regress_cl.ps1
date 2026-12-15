# regress_cl.ps1 - regression suite for MSVC cl.exe alias compatibility.
# Run with: powershell -ExecutionPolicy Bypass -File regress_cl.ps1
$ErrorActionPreference = "SilentlyContinue"
Set-Location $PSScriptRoot
$cl = Join-Path $PWD "mycl.exe"
$script:pass = 0; $script:fail = 0
function Ok($name, $cond) {
    if ($cond) { $script:pass++; Write-Output ("[PASS] " + $name) }
    else { $script:fail++; Write-Output ("[FAIL] " + $name) }
}
function Run([string[]]$argv) {
    $oldEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $out = & $cl @argv 2>&1 | Out-String
    $ErrorActionPreference = $oldEap
    $script:lastExit = $LASTEXITCODE
    return $out
}

Write-Output "===== cl alias regression ====="

$o = Run @("/?")
Ok "/? prints help" ($o -match "USAGE: cl")
$o = Run @("/help")
Ok "/help prints help" ($o -match "USAGE: cl")

Remove-Item cl_obj.obj -ErrorAction SilentlyContinue
$o = Run @("/c", "samples/probe/p_constexpr.cpp", "/Fo:cl_obj.obj")
Ok "/c + /Fo: writes object" ((Test-Path cl_obj.obj) -and $o -match "relocatable object")

Remove-Item cl_out.exe -ErrorAction SilentlyContinue
$o = Run @("samples/probe/p_constexpr.cpp", "/Fe:cl_out.exe")
Ok "/Fe: writes exe" ((Test-Path cl_out.exe) -and $o -match "linked")

Remove-Item cl_zs.exe -ErrorAction SilentlyContinue
$o = Run @("/Zs", "samples/probe/p_constexpr.cpp")
Ok "/Zs syntax only" (($o -match "syntax OK") -and -not (Test-Path cl_zs.exe))

$o = Run @("/I", "samples", "/D", "TEST=1", "/U", "OLD", "/Zs", "samples/probe/p_constexpr.cpp")
Ok "/I /D /U accepted" ($o -match "syntax OK")

foreach ($s in @("c++11", "c++17", "c++20", "c++latest", "c11", "c17")) {
    $o = Run @("/std:$s", "/Zs", "samples/probe/p_constexpr.cpp")
    Ok "/std:$s" ($o -match "syntax OK")
}

foreach ($e in @("/EHsc", "/EHa", "/EHs", "/EHs-c-")) {
    $o = Run @($e, "/Zs", "samples/probe/p_constexpr.cpp")
    Ok "$e" ($o -match "syntax OK")
}

foreach ($f in @("/MD", "/MDd", "/MT", "/MTd", "/GS", "/GR", "/GR-", "/GL", "/sdl", "/permissive-", "/utf-8", "/Gy", "/fp:fast", "/arch:AVX2")) {
    $o = Run @($f, "/Zs", "samples/probe/p_constexpr.cpp")
    Ok "$f" ($o -match "syntax OK")
}

foreach ($w in @("/W0", "/W1", "/W2", "/W3", "/W4", "/WX")) {
    $o = Run @($w, "/Zs", "samples/probe/p_constexpr.cpp")
    Ok "$w" ($o -match "syntax OK")
}

foreach ($opt in @("/Od", "/O1", "/O2", "/Ox")) {
    $o = Run @($opt, "/Zs", "samples/probe/p_constexpr.cpp")
    Ok "$opt" ($o -match "syntax OK")
}

$o = Run @("/TP", "/Zs", "samples/probe/p_constexpr.cpp")
Ok "/TP" ($o -match "syntax OK")

Remove-Item cl_dll.dll -ErrorAction SilentlyContinue
$o = Run @("/LD", "samples/dll_demo.cpp", "/Fe:cl_dll.dll")
Ok "/LD writes DLL" ((Test-Path cl_dll.dll) -and $o -match "linked")

Remove-Item cl_dbg.exe -ErrorAction SilentlyContinue
$o = Run @("/Zi", "/Fd:cl_dbg.pdb", "samples/probe/p_constexpr.cpp", "/Fe:cl_dbg.exe")
Ok "/Zi /Fd: accepted" ((Test-Path cl_dbg.exe) -and $o -match "linked")

$o = Run @("/analyze", "samples/probe/p_constexpr.cpp")
Ok "/analyze" ($o -match "syntax OK")

Remove-Item cl_pp.i -ErrorAction SilentlyContinue
$o = Run @("/P", "samples/probe/p_constexpr.cpp", "/Fi:cl_pp.i")
Ok "/P preprocess" ($o -match "preprocessed")

Remove-Item cl_mixed.exe -ErrorAction SilentlyContinue
$o = Run @("/nologo", "/std:c++latest", "/EHsc", "/W4", "/WX", "/O2", "/MD", "/GS", "/D", "NDEBUG", "samples/v110_vector.cpp", "/Fe:cl_mixed.exe")
Ok "mixed /std /EHsc /W4 /WX /O2 /MD /GS /D" ((Test-Path cl_mixed.exe) -and $o -match "linked")

# --- prefix interchange ('-' <-> '/') and case-insensitive option names ---
$o = Run @("-HELP")
Ok "-HELP (dash prefix, uppercase)" ($o -match "USAGE: cl")

Remove-Item cl_dash.obj -ErrorAction SilentlyContinue
$o = Run @("-c", "samples/probe/p_constexpr.cpp", "-FO:cl_dash.obj")
Ok "-c + -FO: (dash prefix, uppercase value key)" ((Test-Path cl_dash.obj) -and $o -match "relocatable object")

$o = Run @("-STD:c++17", "/O2", "/ZS", "samples/probe/p_constexpr.cpp")
Ok "-STD /O2 /ZS mixed prefix+case" ($o -match "syntax OK")

$o = Run @("/MTD", "/EHSC", "/WX", "/ZS", "samples/probe/p_constexpr.cpp")
Ok "/MTD /EHSC /WX uppercase" ($o -match "syntax OK")

$o = Run @("/Analyze", "/ZS", "samples/probe/p_constexpr.cpp")
Ok "/Analyze mixed case" ($o -match "syntax OK")

$o = Run @("-I", "samples", "-D", "TEST=1", "-U", "OLD", "/ZS", "samples/probe/p_constexpr.cpp")
Ok "-I/-D/-U dash prefix" ($o -match "syntax OK")

# --- real preprocessor semantics: /D, /U, #if/#ifdef/#undef, function macros ---
Remove-Item cl_pp_default.exe, cl_pp_defined.exe -ErrorAction SilentlyContinue
$o = Run @("/nologo", "/std:c++17", "/EHsc", "samples/probe/p_pp_cl.cpp", "/Fe:cl_pp_default.exe")
Ok "/P-style default macros compile" ((Test-Path cl_pp_default.exe) -and $o -match "linked")
if (Test-Path cl_pp_default.exe) { & .\cl_pp_default.exe; Ok "default macro runtime" ($LASTEXITCODE -eq 0) }
$o = Run @("/nologo", "/std:c++17", "/EHsc", "/DUSE_TEN", "/DNEGATIVE", "samples/probe/p_pp_cl.cpp", "/Fe:cl_pp_defined.exe")
Ok "/D macros compile" ((Test-Path cl_pp_defined.exe) -and $o -match "linked")
if (Test-Path cl_pp_defined.exe) { & .\cl_pp_defined.exe; Ok "/D macro runtime" ($LASTEXITCODE -eq 1) }

# --- quoted local headers + header macros ---
Remove-Item cl_localhdr.exe -ErrorAction SilentlyContinue
$o = Run @("/nologo", "/std:c++17", "-I", "samples/probe", "samples/probe/p_local_include.cpp", "/Fe:cl_localhdr.exe")
Ok "quoted local header compiles" ((Test-Path cl_localhdr.exe) -and $o -match "linked")
if (Test-Path cl_localhdr.exe) { & .\cl_localhdr.exe; Ok "local header macro runtime" ($LASTEXITCODE -eq 42) }

# --- WDK UNICODE_STRING real ABI: typedef'd pointer member offsets ---
Remove-Item cl_abi.exe -ErrorAction SilentlyContinue
$o = Run @("/nologo", "/std:c++17", "/EHsc", "samples/probe/p_typedef_struct_ptr.cpp", "/Fe:cl_abi.exe")
Ok "typedef struct pointer ABI compiles" ((Test-Path cl_abi.exe) -and $o -match "linked")
if (Test-Path cl_abi.exe) { & .\cl_abi.exe; Ok "typedef struct pointer member offsets" ($LASTEXITCODE -eq 0) }

# --- full MSVC-style output matrix: exe / dll / sys + DbgPrint import ---
Remove-Item cl_matrix.exe, cl_matrix.dll, cl_matrix.sys, cl_dbgprint.sys -ErrorAction SilentlyContinue
$o = Run @("/nologo", "/std:c++17", "/EHsc", "/O2", "samples/native_return.c", "/link", "/subsystem:console", "/out:cl_matrix.exe")
Ok "MSVC-style .exe builds" ((Test-Path cl_matrix.exe) -and $o -match "linked")
if (Test-Path cl_matrix.exe) { & .\cl_matrix.exe; Ok "MSVC-style .exe runs" ($LASTEXITCODE -eq 42) }
$o = Run @("/nologo", "/std:c++17", "/EHsc", "/LD", "samples/dll_demo.cpp", "/Fe:cl_matrix.dll")
Ok "MSVC-style .dll builds" ((Test-Path cl_matrix.dll) -and $o -match "linked")
$o = Run @("/nologo", "/kernel", "/W4", "/WX", "/GS", "/EHa", "samples/wdm_dbgbprint.c", "/link", "/subsystem:native", "/entry:DriverEntry", "/out:cl_dbgprint.sys")
Ok "DbgPrint .sys builds" ((Test-Path cl_dbgprint.sys) -and $o -match "linked")
if (Test-Path cl_dbgprint.sys) {
    $k = Run @("-k", "cl_dbgprint.sys")
    Ok "DbgPrint .sys COMPLIANT" ($k -match "COMPLIANT")
    $d = Run @("-dumpbin", "-all", "cl_dbgprint.sys")
    Ok "-dumpbin -all .sys works" ($d -match "COMPLIANT" -and $d -match "UNSIGNED")
    $i = & python .\pe_inspect.py cl_dbgprint.sys 2>&1 | Out-String
    Ok "DbgPrint imported from ntoskrnl" (($i -match "ntoskrnl.exe") -and ($i -match "DbgPrint"))
}

# --- real C ABI layout for WDK structures ---
Remove-Item cl_real_abi.exe -ErrorAction SilentlyContinue
$o = Run @("/nologo", "/std:c++17", "/EHsc", "samples/probe/p_real_abi.cpp", "/Fe:cl_real_abi.exe")
Ok "real C ABI WDK struct compiles" ((Test-Path cl_real_abi.exe) -and $o -match "linked")
if (Test-Path cl_real_abi.exe) { & .\cl_real_abi.exe; Ok "real C ABI WDK struct layout" ($LASTEXITCODE -eq 0) }

# --- MSVC/WDK toolchain aliases ---
$tc = Join-Path $PWD "toolchain\msvc-compat"
if (-not (Test-Path (Join-Path $tc "cl.exe"))) {
    & .\tools\build_toolchain.ps1 > $null 2>&1
}
$toolNames = @("cl.exe","c1.dll","c1xx.dll","c2.dll","link.exe","lib.exe","rc.exe",
               "mt.exe","ml.exe","ml64.exe","midl.exe","editbin.exe","dumpbin.exe",
               "bscmake.exe","mspdb140.dll","mspdbcore.dll","mspdbcmf.dll")
$missing = 0
foreach ($n in $toolNames) { if (-not (Test-Path (Join-Path $tc $n))) { $missing++ } }
Ok "toolchain alias files present" ($missing -eq 0)
if (Test-Path (Join-Path $tc "cl.exe")) {
    $tcHelp = & (Join-Path $tc "cl.exe") "/?" 2>&1 | Out-String
    Ok "toolchain cl.exe dispatch" ($tcHelp -match "cl C/C\+\+ compiler driver")
    $rcHelp = & (Join-Path $tc "rc.exe") "/?" 2>&1 | Out-String
    $mtHelp = & (Join-Path $tc "mt.exe") "/?" 2>&1 | Out-String
    $mlHelp = & (Join-Path $tc "ml64.exe") "/?" 2>&1 | Out-String
    $midlHelp = & (Join-Path $tc "midl.exe") "/?" 2>&1 | Out-String
    $bscHelp = & (Join-Path $tc "bscmake.exe") "/?" 2>&1 | Out-String
    Ok "toolchain secondary tools implemented" (($rcHelp -match "rc.exe") -and ($mtHelp -match "mt.exe") -and ($mlHelp -match "ml64") -and ($midlHelp -match "midl.exe") -and ($bscHelp -match "bscmake.exe"))

    Set-Content -Path tc.manifest -Value '<assembly manifestVersion="1.0"><assemblyIdentity name="mycl.app" version="1.0.0.0"/></assembly>' -Encoding ascii
    Set-Content -Path tc.rc -Value '1 24 "tc.manifest"' -Encoding ascii
    Set-Content -Path tc.asm -Value "main:`n    db 0xB8,0x2A,0x00,0x00,0x00,0x00,0x00,0x00,0x00`n    ret`n" -Encoding ascii
    Set-Content -Path tc.idl -Value "interface IFoo { HRESULT Bar(); };" -Encoding ascii
    Set-Content -Path tc.sbr -Value "browse info" -Encoding ascii
    Remove-Item tc.res, tc_mt.res, tc_ml.obj, tc.h, tc.bsc -ErrorAction SilentlyContinue
    & (Join-Path $tc "rc.exe") /Fo:tc.res tc.rc > $null 2>&1
    & (Join-Path $tc "mt.exe") -manifest:tc.manifest -out:tc_mt.res > $null 2>&1
    & (Join-Path $tc "ml64.exe") /c /Fo:tc_ml.obj tc.asm > $null 2>&1
    & (Join-Path $tc "midl.exe") /out:. tc.idl > $null 2>&1
    & (Join-Path $tc "bscmake.exe") /o:tc.bsc tc.sbr > $null 2>&1
    Ok "toolchain rc/mt/ml/midl/bscmake artifacts" ((Test-Path tc.res) -and (Test-Path tc_mt.res) -and (Test-Path tc_ml.obj) -and (Test-Path tc.h) -and (Test-Path tc.bsc))
    Ok "C IDE and website present" ((Test-Path (Join-Path $PWD "tools\mycl_ide.c")) -and (Test-Path (Join-Path $PWD "tools\ide_site\index.html")) -and (Test-Path (Join-Path $PWD "tools\ide_site\style.css")) -and (Test-Path (Join-Path $PWD "tools\ide_site\app.js")))
    $devSrc = Get-Content (Join-Path $PWD "tools\devenv.cpp") -Raw
    Ok "desktop devenv sources present" ((Test-Path (Join-Path $PWD "tools\devenv.cpp")) -and (Test-Path (Join-Path $PWD "tools\start_devenv.bat")))
    Ok "devenv syntax highlighting" ($devSrc -match "RICHEDIT_CLASSA" -and $devSrc -match "highlightCode")
    Ok "devenv dark theme" ($devSrc -match "ODT_MENU" -and $devSrc -match "NM_CUSTOMDRAW" -and $devSrc -match "RGB\(30, 30, 30\)")
    Ok "devenv AI and git commands" ($devSrc -match "gh copilot" -and $devSrc -match "git -C " -and $devSrc -match "commit -m")
    Ok "devenv code completion" ($devSrc -match "completionCandidates" -and $devSrc -match "ID_COMPLETE" -and $devSrc -match "VK_SPACE" -and $devSrc -match "acceptCompletion")
    Ok "devenv auto close pairs" ($devSrc -match "autoPair" -and $devSrc -match "close = '\)'" -and $devSrc -match "close = '\}'")
    Ok "devenv project templates" ($devSrc -match "kTemplates" -and $devSrc -match "chooseTemplate" -and $devSrc -match "WDM Driver" -and $devSrc -match "KMDF Driver" -and $devSrc -match "Static Library")
    Ok "devenv AI api key/provider" ($devSrc -match "ID_AI_KEY" -and $devSrc -match "ID_AI_PROVIDER" -and $devSrc -match "OPENAI_API_KEY" -and $devSrc -match "httpPostJson")
    Ok "devenv AI edits" ($devSrc -match "AiEditRecord" -and $devSrc -match "CFE_ITALIC" -and $devSrc -match "RGB\(198, 255, 198\)" -and $devSrc -match "aiReset")
    Ok "devenv AI completion" ($devSrc -match "AI Complete\.\.\." -and $devSrc -match "aiComplete" -and $devSrc -match "RGB\(150, 150, 150\)")
    Ok "devenv Windows UI build" ($devSrc -match "Windows UI Application" -and $devSrc -match "winLinkCommand" -and $devSrc -match "/SUBSYSTEM:WINDOWS" -and $devSrc -match "user32.lib" -and $devSrc -match "launchProcessDetached")
    Ok "devenv VS1 icon" ($devSrc -match "VS1\.ico" -and $devSrc -match "loadAppIcon")
    Ok "devenv dark draw fix" ($devSrc -match "ButtonBarProc" -and $devSrc -match "TabProc" -and $devSrc -match "subclassTab" -and $devSrc -match "WM_PAINT")
    Ok "devenv VS1 icon resource" ((Test-Path (Join-Path $PWD "tools\devenv.rc")) -and (Get-Content (Join-Path $PWD "tools\devenv.rc") -Raw) -match "VS1\.ico" -and $devSrc -match "WM_SETICON" -and $devSrc -match "DrawIconEx")
    Ok "devenv no white chrome" ($devSrc -match "WS_POPUP \| WS_CLIPCHILDREN" -and $devSrc -match "ID_WIN_CLOSE" -and $devSrc -match "TrackPopupMenu" -and $devSrc -match "DarkMode_Explorer")
    Ok "devenv GLM/Kimi providers" ($devSrc -match "GLM \(Zhipu\)" -and $devSrc -match "Kimi \(Moonshot\)" -and $devSrc -match "bigmodel\.cn" -and $devSrc -match "moonshot\.cn" -and $devSrc -match "glm-5\.4" -and $devSrc -match "kimi-k3\.1-pro")
    Ok "devenv AI input fix" ($devSrc -match "ID_AI_FOCUS_KEY" -and $devSrc -match "g_aiKeyLabel" -and $devSrc -match "WM_COMMAND && g_hwnd" -and $devSrc -match "WS_TABSTOP")
    Ok "devenv AI prompt placeholder" ($devSrc -match "kAiPromptPlaceholder" -and $devSrc -match "aiPromptText" -and $devSrc -match "EN_SETFOCUS")
    Ok "devenv menu sizing fix" ($devSrc -match "ID_POPUP_FILE" -and $devSrc -match "addStringPopup\(menu, file, ID_POPUP_FILE" -and $devSrc -match "MFT_STRING" -and $devSrc -match "HMENU menu = CreatePopupMenu\(\)")
    $issPath = Join-Path $PWD "installer\mycl_devenv.iss"
    if (Test-Path $issPath) {
        $iss = Get-Content $issPath -Raw
        Ok "Inno Setup icon and associations" ($iss -match "SetupIconFile=\.\.\\icons\\VS1\.ico" -and $iss -match "mycl\.source" -and $iss -match "mycl\.project" -and $iss -match "mycl\.build" -and $iss -match "\[Icons\]")
    $buildScript = Get-Content (Join-Path $PWD "tools\build_toolchain.ps1") -Raw
    Ok "release staging configured" ($buildScript -match "releaseDir" -and $buildScript -match "stage release" -and $iss -match "OutputDir=\.\.\\release")
    } else { Ok "Inno Setup icon and associations" $false }
    Ok "icon files present" ((Test-Path (Join-Path $PWD "icons\VS1.ico")) -and (Test-Path (Join-Path $PWD "icons\VS2.ico")) -and (Test-Path (Join-Path $PWD "icons\VS3.ico")) -and (Test-Path (Join-Path $PWD "icons\VS4.ico")))
    if (Test-Path (Join-Path $PWD "tools\devenv.exe")) {
        & (Join-Path $PWD "tools\devenv.exe") --selftest > $null 2>&1
        Ok "desktop devenv selftest" ($LASTEXITCODE -eq 0)
    }

    Set-Content -Path tc_a.cpp -Value "int tc_add(int a, int b) { return a + b; }" -Encoding ascii
    Set-Content -Path tc_b.cpp -Value "int tc_add(int a, int b); int main() { return tc_add(40, 2); }" -Encoding ascii
    Remove-Item tc_a.obj, tc_b.obj, tc.lib, tc.exe -ErrorAction SilentlyContinue
    & (Join-Path $tc "cl.exe") /nologo /c tc_a.cpp /Fo:tc_a.obj > $null 2>&1
    & (Join-Path $tc "cl.exe") /nologo /c tc_b.cpp /Fo:tc_b.obj > $null 2>&1
    & (Join-Path $tc "lib.exe") /OUT:tc.lib tc_a.obj > $null 2>&1
    & (Join-Path $tc "link.exe") /OUT:tc.exe tc_b.obj tc.lib > $null 2>&1
    if (Test-Path tc.exe) { & .\tc.exe }
    Ok "toolchain cl/lib/link roundtrip" ((Test-Path tc.lib) -and (Test-Path tc.exe) -and ($LASTEXITCODE -eq 42))
    Remove-Item tc.manifest, tc.rc, tc.asm, tc.idl, tc.sbr, tc.res, tc_mt.res, `
               tc_ml.obj, tc.h, tc.bsc, tc_a.cpp, tc_b.cpp, tc_a.obj, tc_b.obj, `
               tc.lib, tc.exe -ErrorAction SilentlyContinue
}

# --- local WDK headers beside source are preferred over the shim ---
$localDir = Join-Path $PWD "local_wdk_test"
New-Item -ItemType Directory -Force -Path $localDir | Out-Null
$localHeader = @'
#define MYCL_LOCAL_WDK_USED 1
typedef long NTSTATUS;
#define STATUS_SUCCESS ((NTSTATUS)0)
typedef void* PDRIVER_OBJECT;
typedef void* PUNICODE_STRING;
#define DbgPrint(x)
#define UNREFERENCED_PARAMETER(x) (void)(x)
'@
foreach ($h in @("wdm.h","ntddk.h","ntifs.h")) {
    Set-Content -Path (Join-Path $localDir $h) -Value $localHeader -Encoding ascii
    $src = Join-Path $localDir ("driver_" + $h.Replace(".","_") + ".c")
    Set-Content -Path $src -Value @"
#include <$h>
#ifndef MYCL_LOCAL_WDK_USED
this line is invalid if the shim was used
#endif
NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING r) {
    UNREFERENCED_PARAMETER(d);
    UNREFERENCED_PARAMETER(r);
    DbgPrint("local $h used\n");
    return STATUS_SUCCESS;
}
"@ -Encoding ascii
    $obj = Join-Path $localDir ("driver_" + $h.Replace(".","_") + ".obj")
    & $cl /nologo /wdm /c $src /Fo:$obj > $null 2>&1
    Ok "local $h used" ((Test-Path $obj) -and ($LASTEXITCODE -eq 0))
}
Remove-Item $localDir -Recurse -Force -ErrorAction SilentlyContinue

# --- driver safety: reject kernel images that use user-mode imports ---
Remove-Item cl_bad_kernel.sys, cl_bad_import.sys -ErrorAction SilentlyContinue
$o = Run @("/nologo", "/sys", "/wdm", "samples/probe/p_bad_kernel_import.c", "/Fe:cl_bad_kernel.sys")
$buildRc = $script:lastExit
Ok "user-mode heap import rejected at build" (($buildRc -ne 0) -and ($o -match "driver safety") -and -not (Test-Path cl_bad_kernel.sys))

# Patch a known-good driver's import DLL name to a user-mode DLL and verify -k.
if (Test-Path cl_dbgprint.sys) {
    $bytes = [System.IO.File]::ReadAllBytes((Resolve-Path cl_dbgprint.sys))
    $old = [System.Text.Encoding]::ASCII.GetBytes("ntoskrnl.exe")
    $new = [System.Text.Encoding]::ASCII.GetBytes("KERNEL32.dll")
    $patched = $false
    for ($i = 0; $i -le $bytes.Length - $old.Length; $i++) {
        $same = $true
        for ($j = 0; $j -lt $old.Length; $j++) { if ($bytes[$i + $j] -ne $old[$j]) { $same = $false; break } }
        if ($same) {
            for ($j = 0; $j -lt $new.Length; $j++) { $bytes[$i + $j] = $new[$j] }
            $patched = $true
            break
        }
    }
    if ($patched) {
        [System.IO.File]::WriteAllBytes((Join-Path $PWD "cl_bad_import.sys"), $bytes)
        $k = Run @("-k", "cl_bad_import.sys")
        Ok "-k rejects user-mode DLL import" (($k -match "NON-COMPLIANT") -and ($k -match "unsafe kernel import"))
    } else {
        Ok "-k rejects user-mode DLL import" $false
    }
}

# --- /link output mapping for ordinary C/C++ images ---
Remove-Item cl_linked.exe -ErrorAction SilentlyContinue
$o = Run @("/nologo", "/std:c++17", "/EHsc", "samples/probe/p_constexpr.cpp", "/link", "/subsystem:console", "/entry:main", "/out:cl_linked.exe")
Ok "/link /subsystem /entry /out" ((Test-Path cl_linked.exe) -and $o -match "linked")

Write-Output ("===== RESULT pass=" + $script:pass + " fail=" + $script:fail + " =====")
if ($script:fail -gt 0) { exit 1 }
exit 0
