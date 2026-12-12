# regress_full.ps1 - full functional regression for the mycl pure backend.
# Compiles each sample with mycl.exe and runs the produced exe, checking the
# process exit code against the expected value encoded in the sample source.
$ErrorActionPreference = "SilentlyContinue"
Set-Location $PSScriptRoot
$cl = Join-Path $PWD "mycl.exe"
$script:pass = 0; $script:fail = 0
function Ok($name, $cond, $detail) {
    if ($cond) { $script:pass++; Write-Output ("[PASS] " + $name) }
    else { $script:fail++; Write-Output ("[FAIL] " + $name + "  " + $detail) }
}
function BuildAndRun($src, $expected, $name, [string[]]$extra) {
    $exe = Join-Path $PWD ("rt_" + $name + ".exe")
    Remove-Item $exe -ErrorAction SilentlyContinue
    $argv = @($src) + $extra + @("/Fe:$exe")
    $out = & $cl @argv 2>&1 | Out-String
    $bc = $LASTEXITCODE
    if ($bc -ne 0 -or -not (Test-Path $exe)) {
        Ok $name $false ("build exit=$bc; " + ($out -split "`n" | Select-Object -Last 2) -join " ")
        return
    }
    & $exe 2>&1 | Out-Null
    $rc = $LASTEXITCODE
    Ok $name ($rc -eq $expected) ("exit=$rc expected=$expected")
}

Write-Output "===== core + probes ====="
BuildAndRun "samples/native_return.c"      42 "native_return" @()
BuildAndRun "samples/probe/p_const_ref.cpp"     42 "p_const_ref" @()
BuildAndRun "samples/probe/p_constexpr.cpp"     42 "p_constexpr" @()
BuildAndRun "samples/probe/p_ctor.cpp"          42 "p_ctor" @()
BuildAndRun "samples/probe/p_enum_class.cpp"     2 "p_enum_class" @()
BuildAndRun "samples/probe/p_funcptr.cpp"       42 "p_funcptr" @()
BuildAndRun "samples/probe/p_inherit.cpp"       42 "p_inherit" @()
BuildAndRun "samples/probe/p_new_delete.cpp"    42 "p_new_delete" @()
BuildAndRun "samples/probe/p_op_overload.cpp"   42 "p_op_overload" @()
BuildAndRun "samples/probe/p_static_assert.cpp" 42 "p_static_assert" @()
BuildAndRun "samples/probe/p_template_fn.cpp"   42 "p_template_fn" @()
BuildAndRun "samples/probe/p_baseptr.cpp"       40 "p_baseptr" @()

Write-Output "===== v1.10 STL + v1.11 lambdas ====="
BuildAndRun "samples/v110_vector.cpp"       10 "v110_vector" @()
BuildAndRun "samples/v110_string.cpp"       10 "v110_string" @()
BuildAndRun "samples/v110_unorderedmap.cpp" 42 "v110_unorderedmap" @()
BuildAndRun "samples/v110_typedef.cpp"      42 "v110_typedef" @()
BuildAndRun "samples/v110_namespace.cpp"    42 "v110_namespace" @()
BuildAndRun "samples/v110_outofclass.cpp"   42 "v110_outofclass" @()
BuildAndRun "samples/v110_rangefor.cpp"     10 "v110_rangefor" @()
BuildAndRun "samples/v110_ternary.cpp"      42 "v110_ternary" @()
BuildAndRun "samples/v110_sizeof.cpp"       42 "v110_sizeof" @()
BuildAndRun "samples/v111_lambda_basic.cpp" 42 "v111_lambda_basic" @()
BuildAndRun "samples/v111_lambda_capture_value.cpp" 42 "v111_lambda_capture_value" @()
BuildAndRun "samples/v111_lambda_capture_ref.cpp"   42 "v111_lambda_capture_ref" @()
BuildAndRun "samples/v111_lambda_mixed_capture.cpp" 42 "v111_lambda_mixed_capture" @()
BuildAndRun "samples/v111_lambda_nested.cpp"        42 "v111_lambda_nested" @()
BuildAndRun "samples/v111_lambda_this.cpp"          42 "v111_lambda_this" @()
BuildAndRun "samples/v111_lambda_direct.cpp"        42 "v111_lambda_direct" @()

Write-Output ("===== RESULT pass=" + $script:pass + " fail=" + $script:fail + " =====")
if ($script:fail -gt 0) { exit 1 }
exit 0
