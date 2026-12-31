# EvaPulse TotoroBuddy — one-command Windows flash + hardware verify.
# PowerShell 5.1 compatible.
#
#   .\TotoroBuddy\tools\flash_and_verify.ps1
#   .\TotoroBuddy\tools\flash_and_verify.ps1 -Port COM5 -SkipExport -SkipTests -Sweep

[CmdletBinding()]
param(
    [string]$Port = "COM5",
    [switch]$SkipExport,
    [switch]$SkipTests,
    [switch]$Sweep
)

$ErrorActionPreference = "Stop"

$ToolsDir = $PSScriptRoot
$BuddyDir = Split-Path -Parent $ToolsDir
$RepoRoot = Split-Path -Parent $BuddyDir
$Fqbn = "esp32:esp32:esp32:PartitionScheme=huge_app"
$SketchDir = $BuddyDir

function Write-Step {
    param([string]$Message)
    Write-Host ""
    Write-Host "==> $Message"
}

function Invoke-Checked {
    param(
        [string]$FilePath,
        [string[]]$ArgumentList,
        [string]$FailMessage
    )
    & $FilePath @ArgumentList
    if ($LASTEXITCODE -ne 0) {
        throw "$FailMessage (exit $LASTEXITCODE)"
    }
}

function Resolve-Python {
    $candidates = @("python", "py")
    foreach ($name in $candidates) {
        $cmd = Get-Command $name -ErrorAction SilentlyContinue
        if ($null -ne $cmd) {
            return $cmd.Source
        }
    }
    throw "Python was not found on PATH (tried python, py)."
}

function Resolve-ArduinoCli {
    $cmd = Get-Command "arduino-cli" -ErrorAction SilentlyContinue
    if ($null -ne $cmd) {
        return $cmd.Source
    }
    $bundled = "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
    if (Test-Path -LiteralPath $bundled) {
        return $bundled
    }
    throw "arduino-cli was not found on PATH or in the Arduino IDE install folder."
}

Set-Location -LiteralPath $RepoRoot

$python = Resolve-Python
$cli = Resolve-ArduinoCli

Write-Host "TotoroBuddy flash_and_verify"
Write-Host "repo:   $RepoRoot"
Write-Host "port:   $Port"
Write-Host "python: $python"
Write-Host "cli:    $cli"

if (-not $SkipExport) {
    Write-Step "Export LinkClick sprites"
    $exportPy = Join-Path $ToolsDir "export_linkclick_sprites.py"
    Invoke-Checked -FilePath $python -ArgumentList @($exportPy) -FailMessage "Sprite export failed"
} else {
    Write-Step "Skip sprite export (-SkipExport)"
}

if (-not $SkipTests) {
    Write-Step "Run host tests"
    $testsPy = Join-Path $BuddyDir "tests\run_all_tests.py"
    Invoke-Checked -FilePath $python -ArgumentList @($testsPy) -FailMessage "Host tests failed"
} else {
    Write-Step "Skip host tests (-SkipTests)"
}

Write-Step "Compile and upload firmware ($Fqbn)"
Invoke-Checked -FilePath $cli -ArgumentList @(
    "compile",
    "--upload",
    "-p", $Port,
    "--fqbn", $Fqbn,
    $SketchDir
) -FailMessage "arduino-cli compile/upload failed"

Write-Step "Verify hardware on $Port"
$verifyPy = Join-Path $ToolsDir "verify_hardware.py"
$verifyArgs = @($verifyPy, "--port", $Port)
if ($Sweep) {
    $verifyArgs += "--sweep"
}
Invoke-Checked -FilePath $python -ArgumentList $verifyArgs -FailMessage "Hardware verification failed"

Write-Host ""
Write-Host "FLASH_AND_VERIFY_OK port=$Port"
exit 0
