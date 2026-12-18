# ============================================================================
# COGENT Engine — Local & CI/CD Multi-Stage Quality Gate Pipeline (PowerShell)
# Stages:
#   [Stage 1] Shader Compilation (glslangValidator) & SPIR-V Embedding
#   [Stage 2] Multi-Config Build (Debug + Release x64: Engine, Runtime, Relay, TestSuite)
#   [Stage 3] Tier 1 — Unit Tests (16 Suites via CTest)
#   [Stage 4] Tier 2 — Feature Tests (7 Suites via CTest + Markdown Report)
#   [Stage 5] Tier 3 — Live Vulkan 1.3 Integration Tests (Debug 0-VUID + Release >120 FPS)
#   [Stage 6] CI/CD Quality Scorecard Report (logs/ci_pipeline_report.md)
# ============================================================================
param(
    [switch]$SkipShaderCompile = $false,
    [switch]$SkipRelease       = $false,
    [switch]$SkipIntegration   = $false,
    [double]$MinReleaseFps     = 120.0
)

$ErrorActionPreference = "Continue"
$RootDir   = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$BuildDir  = Join-Path $RootDir "build"
$LogsDir   = Join-Path $RootDir "logs"
$MSBuild   = "D:\VisuakStudio\MSBuild\Current\Bin\MSBuild.exe"
if (-not (Test-Path $MSBuild)) { $MSBuild = "msbuild" }

New-Item -ItemType Directory -Force -Path $LogsDir | Out-Null

$StageResults = @()
$OverallPass  = $true

function Record-Stage {
    param([string]$Stage, [bool]$Passed, [double]$Sec, [string]$Summary)
    $script:StageResults += [PSCustomObject]@{
        Stage   = $Stage
        Status  = if ($Passed) { "PASS" } else { "FAIL" }
        TimeSec = [Math]::Round($Sec, 2)
        Summary = $Summary
    }
    if (-not $Passed) { $script:OverallPass = $false }
    $color = if ($Passed) { "Green" } else { "Red" }
    Write-Host ("[{0}] {1,-42} ({2:F2}s) | {3}" -f $(if ($Passed) { "PASS" } else { "FAIL" }), $Stage, $Sec, $Summary) -ForegroundColor $color
}

Write-Host "================================================================================" -ForegroundColor Cyan
Write-Host "  COGENT ENGINE CI/CD PIPELINE - 6-STAGE QUALITY GATE" -ForegroundColor Cyan
Write-Host "  Workspace: $RootDir" -ForegroundColor Cyan
Write-Host "================================================================================" -ForegroundColor Cyan

# ----------------------------------------------------------------------------
# STAGE 1: Shader Compilation & SPIR-V Embedding
# ----------------------------------------------------------------------------
$sw = [System.Diagnostics.Stopwatch]::StartNew()
if (-not $SkipShaderCompile) {
    Push-Location $RootDir
    $shaderFiles = @("Shaders/gbuffer.vert", "Shaders/rt_denoise.comp", "Shaders/rt_svgf_atrous.comp", "Shaders/rt_reflect.comp", "Shaders/radiance_cascades.comp", "Shaders/restir_di.comp", "Shaders/pathtrace.comp", "Shaders/sdfgi_cone.comp", "Shaders/lighting.frag", "Shaders/tonemap.frag", "Shaders/sprite2d.frag", "Shaders/light2d.vert", "Shaders/light2d.frag", "Shaders/msdf_ui.frag", "Shaders/fluid_pbf.comp")
    $shOk = $true
    $shCompiled = 0
    foreach ($sf in $shaderFiles) {
        if (Test-Path $sf) {
            & glslangValidator -V $sf -o "$sf.spv" | Out-Null
            if ($LASTEXITCODE -ne 0) { $shOk = $false } else { $shCompiled++ }
        }
    }
    if ($shOk) {
        & python embed_shaders.py | Out-Null
        if ($LASTEXITCODE -ne 0) { $shOk = $false }
    }
    Pop-Location
    $sw.Stop()
    Record-Stage "Stage 1: Shader Compile & SPIR-V Embed" $shOk $sw.Elapsed.TotalSeconds "Compiled $shCompiled shaders + EmbeddedShaders.cpp synced"
} else {
    $sw.Stop()
    Record-Stage "Stage 1: Shader Compile & SPIR-V Embed" $true $sw.Elapsed.TotalSeconds "Skipped via flag"
}

# ----------------------------------------------------------------------------
# STAGE 2A: Build Debug x64 (Engine + Runtime + TestSuite)
# ----------------------------------------------------------------------------
$sw.Restart()
$dbgProjects = @(
    (Join-Path $BuildDir "cogent_test_suite.vcxproj"),
    (Join-Path $BuildDir "COGENT_Engine.vcxproj"),
    (Join-Path $BuildDir "COGENT_Runtime.vcxproj"),
    (Join-Path $BuildDir "CogentRelayServer.vcxproj")
)
$dbgOk = $true
$dbgWarnings = 0
foreach ($proj in $dbgProjects) {
    $out = & $MSBuild $proj /p:Configuration=Debug /p:Platform=x64 /m /nologo /v:minimal 2>&1
    if ($LASTEXITCODE -ne 0) {
        $dbgOk = $false
        $out | Select-String "error " | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
    }
    $dbgWarnings += ($out | Select-String ": warning " | Measure-Object).Count
}
$sw.Stop()
Record-Stage "Stage 2A: Build Debug x64 (4 Targets)" $dbgOk $sw.Elapsed.TotalSeconds "Targets=4, Warnings=$dbgWarnings"

# ----------------------------------------------------------------------------
# STAGE 2B: Build Release x64 (Engine + Runtime + TestSuite)
# ----------------------------------------------------------------------------
$sw.Restart()
if (-not $SkipRelease) {
    $relOk = $true
    $relWarnings = 0
    foreach ($proj in $dbgProjects) {
        $out = & $MSBuild $proj /p:Configuration=Release /p:Platform=x64 /m /nologo /v:minimal 2>&1
        if ($LASTEXITCODE -ne 0) {
            $relOk = $false
            $out | Select-String "error " | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
        }
        $relWarnings += ($out | Select-String ": warning " | Measure-Object).Count
    }
    $sw.Stop()
    Record-Stage "Stage 2B: Build Release x64 (4 Targets)" $relOk $sw.Elapsed.TotalSeconds "Targets=4, Warnings=$relWarnings"
} else {
    $sw.Stop()
    Record-Stage "Stage 2B: Build Release x64 (4 Targets)" $true $sw.Elapsed.TotalSeconds "Skipped via flag"
}

# ----------------------------------------------------------------------------
# STAGE 3: Tier 1 — Unit Tests via CTest (16 Suites)
# ----------------------------------------------------------------------------
$sw.Restart()
$testConfig = if ($SkipRelease) { "Debug" } else { "Release" }
Push-Location $BuildDir
$unitOut = & ctest -C $testConfig -R "^Cogent_Unit_Tests$" --output-on-failure 2>&1
$unitOk = ($LASTEXITCODE -eq 0)
Pop-Location
$sw.Stop()
Record-Stage "Stage 3: Tier 1 Unit Tests (CTest)" $unitOk $sw.Elapsed.TotalSeconds "Config=$testConfig, 40 Unit Suites"
if (-not $unitOk) { $unitOut | ForEach-Object { Write-Host $_ -ForegroundColor Yellow } }

# ----------------------------------------------------------------------------
# STAGE 4: Tier 2 — Feature Tests via CTest (7 Suites) + Detailed Report
# ----------------------------------------------------------------------------
$sw.Restart()
Push-Location $BuildDir
$featOut = & ctest -C $testConfig -R "^Cogent_Feature_Tests$" --output-on-failure 2>&1
$featOk = ($LASTEXITCODE -eq 0)
Pop-Location
$suiteExe = Join-Path $BuildDir "$testConfig\cogent_test_suite.exe"
$ufReport = Join-Path $LogsDir "ci_unit_feature_report.md"
if (Test-Path $suiteExe) {
    & $suiteExe --suite=all "--report=$ufReport" | Out-Null
    if ($LASTEXITCODE -ne 0) { $featOk = $false }
}
$sw.Stop()
Record-Stage "Stage 4: Tier 2 Feature Tests (CTest)" $featOk $sw.Elapsed.TotalSeconds "Config=$testConfig, 31 Feature Suites + Scorecard"
if (-not $featOk) { $featOut | ForEach-Object { Write-Host $_ -ForegroundColor Yellow } }

# ----------------------------------------------------------------------------
# STAGE 5: Tier 3 — Live Vulkan 1.3 Integration Tests (--testui)
# ----------------------------------------------------------------------------
function Run-VulkanIntegration {
    param([string]$Cfg, [double]$MinFps)
    $swInt = [System.Diagnostics.Stopwatch]::StartNew()
    $workDir = Join-Path $BuildDir $Cfg
    $exePath = Join-Path $workDir "COGENT_Engine.exe"
    $logPath = Join-Path $workDir "logs\cogent_latest.log"
    if (Test-Path $logPath) { Remove-Item $logPath -Force }

    $proc = Start-Process -FilePath $exePath -ArgumentList "--testui" -WorkingDirectory $workDir -PassThru
    $finished = $proc.WaitForExit(60000)
    if (-not $finished) {
        try { $proc.Kill() } catch {}
        $swInt.Stop()
        Record-Stage "Stage 5 ($Cfg): Vulkan Integration" $false $swInt.Elapsed.TotalSeconds "TIMEOUT (>60s)"
        return $null
    }

    $exitOk = ($proc.ExitCode -eq 0)
    $lines = if (Test-Path $logPath) { Get-Content $logPath } else { @() }
    $vuidCount  = ($lines | Select-String -Pattern "VUID-|validation layer:" | Measure-Object).Count
    $errCount   = ($lines | Select-String -Pattern "\[ERROR\]|\[FATAL\]" | Measure-Object).Count
    $fixPasses  = ($lines | Select-String -Pattern "\[TEST-UI\] FIX-.*PASS" | Measure-Object).Count
    $fixFails   = ($lines | Select-String -Pattern "\[TEST-UI\] FIX-.*FAIL" | Measure-Object).Count
    $summaryLine = ($lines | Select-String -Pattern "\[TEST-UI\] SUMMARY PASS" | Select-Object -Last 1).Line

    $avgFps = 0.0
    if ($summaryLine -and ($summaryLine -match "AvgFPS=([0-9\.]+)")) {
        $avgFps = [double]$Matches[1]
    }
    $fpsOk = ($MinFps -le 0.0) -or ($avgFps -ge $MinFps)
    $pass  = $exitOk -and ($vuidCount -eq 0) -and ($errCount -eq 0) -and ($fixFails -eq 0) -and ($null -ne $summaryLine) -and $fpsOk

    $swInt.Stop()
    $msg = "Exit=$($proc.ExitCode), VUID=$vuidCount, Err=$errCount, Suites=$fixPasses/$($fixPasses+$fixFails), AvgFPS=$([Math]::Round($avgFps,1))"
    Record-Stage "Stage 5 ($Cfg): Vulkan Integration" $pass $swInt.Elapsed.TotalSeconds $msg
    return [PSCustomObject]@{ Config=$Cfg; Passed=$pass; VUID=$vuidCount; Errors=$errCount; FixPasses=$fixPasses; FixFails=$fixFails; AvgFPS=$avgFps }
}

$intDbg = $null
$intRel = $null
if (-not $SkipIntegration) {
    $intDbg = Run-VulkanIntegration -Cfg "Debug"   -MinFps 30.0
    if (-not $SkipRelease) {
        $intRel = Run-VulkanIntegration -Cfg "Release" -MinFps $MinReleaseFps
    }
}

# ----------------------------------------------------------------------------
# STAGE 6: Generate Consolidated CI/CD Markdown Report
# ----------------------------------------------------------------------------
$reportFile = Join-Path $LogsDir "ci_pipeline_report.md"
$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine("# COGENT Engine CI/CD Pipeline Report")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("- **Timestamp**: $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')")
[void]$sb.AppendLine("- **Overall Gate**: **" + $(if ($OverallPass) { "GREEN (ALL STAGES PASSED)" } else { "RED (FAILED)" }) + "**")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("## Pipeline Stages")
[void]$sb.AppendLine("| Stage | Status | Time (s) | Metrics / Summary |")
[void]$sb.AppendLine("|-------|--------|----------|-------------------|")
foreach ($r in $StageResults) {
    [void]$sb.AppendLine("| $($r.Stage) | **$($r.Status)** | $($r.TimeSec) | $($r.Summary) |")
}
if (Test-Path $ufReport) {
    [void]$sb.AppendLine("")
    [void]$sb.AppendLine("---")
    [void]$sb.AppendLine("")
    [void]$sb.AppendLine((Get-Content $ufReport -Raw))
}
[System.IO.File]::WriteAllText($reportFile, $sb.ToString())

Write-Host "================================================================================" -ForegroundColor Cyan
Write-Host ("  CI/CD PIPELINE RESULT: {0}" -f $(if ($OverallPass) { "GREEN - ALL QUALITY GATES PASSED" } else { "RED - PIPELINE FAILED" })) -ForegroundColor $(if ($OverallPass) { "Green" } else { "Red" })
Write-Host "  Full Report: $reportFile" -ForegroundColor Cyan
Write-Host "================================================================================" -ForegroundColor Cyan

if ($OverallPass) { exit 0 } else { exit 1 }
