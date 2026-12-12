$ErrorActionPreference = "SilentlyContinue"
Set-Location (Join-Path $PSScriptRoot "..")
$cl = Join-Path $PWD "mycl.exe"
$results = @()
foreach ($f in (Get-ChildItem audit/*.cpp | Sort-Object Name)) {
    $name = $f.BaseName
    $exe = Join-Path $PWD ("audit/" + $name + ".exe")
    Remove-Item $exe -ErrorAction SilentlyContinue
    $build = & $cl $f.FullName "/Fe:$exe" 2>&1 | Out-String
    $bc = $LASTEXITCODE
    if ($bc -ne 0 -or -not (Test-Path $exe)) {
        $err = ($build -split "`n" | Where-Object { $_ -match "error:" } | Select-Object -First 1).Trim()
        if (-not $err) { $err = "build exit=$bc" }
        $results += [pscustomobject]@{ Probe=$name; Status="BUILD_FAIL"; Exit="-"; Detail=$err }
        continue
    }
    & $exe 2>&1 | Out-Null
    $rc = $LASTEXITCODE
    if ($rc -eq 42) { $st = "PASS" }
    elseif ($rc -gt 255) { $st = "CRASH" }
    else { $st = "WRONG" }
    $results += [pscustomobject]@{ Probe=$name; Status=$st; Exit=$rc; Detail="" }
}
$results | Format-Table -AutoSize | Out-String -Width 200
Write-Output "----- SUMMARY -----"
$results | Group-Object Status | ForEach-Object { Write-Output ($_.Name + " = " + $_.Count) }
$results | Where-Object { $_.Status -ne "PASS" } | ForEach-Object { Write-Output ("[" + $_.Status + "] " + $_.Probe + "  " + $_.Detail) }
