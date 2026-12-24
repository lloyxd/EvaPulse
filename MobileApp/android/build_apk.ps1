# Build the EvaPulse Android APK for Samsung Galaxy A21s (arm64-v8a primary).
# Usage:
#   .\build_apk.ps1
#   .\build_apk.ps1 -DebugBuild
#   .\build_apk.ps1 -Install

[CmdletBinding()]
param(
    [switch]$DebugBuild,
    [switch]$Install
)

$ErrorActionPreference = "Stop"

function Require-Command([string]$Name) {
    if (-not (Get-Command $Name -ErrorAction SilentlyContinue)) {
        throw "Required command '$Name' was not found on PATH."
    }
}

function Find-AndroidHome {
    foreach ($candidate in @(
            $env:ANDROID_HOME,
            $env:ANDROID_SDK_ROOT,
            "$env:LOCALAPPDATA\Android\Sdk",
            "$env:USERPROFILE\AppData\Local\Android\Sdk"
        )) {
        if ($candidate -and (Test-Path $candidate)) {
            return (Resolve-Path $candidate).Path
        }
    }
    throw "ANDROID_HOME is not set and the default Android SDK path was not found."
}

function Find-NdkHome([string]$SdkRoot) {
    foreach ($candidate in @($env:ANDROID_NDK_HOME, $env:NDK_HOME)) {
        if ($candidate -and (Test-Path $candidate)) {
            return (Resolve-Path $candidate).Path
        }
    }
    $ndkRoot = Join-Path $SdkRoot "ndk"
    if (Test-Path $ndkRoot) {
        $latest = Get-ChildItem $ndkRoot -Directory | Sort-Object Name -Descending | Select-Object -First 1
        if ($latest) {
            return $latest.FullName
        }
    }
    $bundle = Join-Path $SdkRoot "ndk-bundle"
    if (Test-Path $bundle) {
        return $bundle
    }
    throw "ANDROID_NDK_HOME is not set and no NDK was found under $SdkRoot."
}

$AndroidDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$MobileAppDir = Split-Path -Parent $AndroidDir
$JniLibs = Join-Path $AndroidDir "app\src\main\jniLibs"

Require-Command "cargo"
Require-Command "rustup"
if (-not (Get-Command "cargo-ndk" -ErrorAction SilentlyContinue)) {
    throw "cargo-ndk is not installed. Run: cargo install cargo-ndk"
}

$sdk = Find-AndroidHome
$ndk = Find-NdkHome $sdk
$env:ANDROID_HOME = $sdk
$env:ANDROID_SDK_ROOT = $sdk
$env:ANDROID_NDK_HOME = $ndk
$env:NDK_HOME = $ndk

Write-Host "ANDROID_HOME=$sdk"
Write-Host "ANDROID_NDK_HOME=$ndk"

rustup target add aarch64-linux-android armv7-linux-androideabi | Out-Host

New-Item -ItemType Directory -Force -Path $JniLibs | Out-Null

Push-Location $MobileAppDir
try {
    Write-Host "Building libevapulse_android.so for arm64-v8a and armeabi-v7a..."
    cargo ndk -t arm64-v8a -t armeabi-v7a -o $JniLibs build -p evapulse-android --release
    if ($LASTEXITCODE -ne 0) {
        throw "cargo-ndk failed with exit code $LASTEXITCODE"
    }
}
finally {
    Pop-Location
}

$gradlew = Join-Path $AndroidDir "gradlew.bat"
$gradleCmd = $null
if (Test-Path $gradlew) {
    $gradleCmd = $gradlew
}
elseif (Get-Command "gradle" -ErrorAction SilentlyContinue) {
    $gradleCmd = "gradle"
}
else {
    throw "Neither gradlew.bat nor gradle was found. Install Gradle or add the wrapper."
}

$task = if ($DebugBuild) { "assembleDebug" } else { "assembleRelease" }
Push-Location $AndroidDir
try {
    Write-Host "Running Gradle $task..."
    & $gradleCmd $task --stacktrace
    if ($LASTEXITCODE -ne 0) {
        throw "Gradle $task failed with exit code $LASTEXITCODE"
    }
}
finally {
    Pop-Location
}

$apk = if ($DebugBuild) {
    Join-Path $AndroidDir "app\build\outputs\apk\debug\app-debug.apk"
}
else {
    Join-Path $AndroidDir "app\build\outputs\apk\release\app-release.apk"
}

if (-not (Test-Path $apk)) {
    throw "APK was not produced at $apk"
}

Write-Host "APK ready: $apk"

if ($Install) {
    Require-Command "adb"
    Write-Host "Installing onto the connected device..."
    adb install -r $apk
    if ($LASTEXITCODE -ne 0) {
        throw "adb install failed with exit code $LASTEXITCODE"
    }
}
