<#
.SYNOPSIS
    Configures a 100% project-local Flutter + Android + Windows Desktop toolchain
    under <repo>\.toolchains so zero SDKs, Gradle caches, or Pub caches are written to C:.
.USAGE
    Dot-source from PowerShell:
        . .\scripts\android_env.ps1
#>

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$ToolchainRoot = Join-Path $RepoRoot '.toolchains'

$env:FLUTTER_ROOT      = Join-Path $ToolchainRoot 'flutter'
$env:PUB_CACHE         = Join-Path $ToolchainRoot 'pub-cache'
$env:JAVA_HOME         = Join-Path $ToolchainRoot 'jdk'
$env:ANDROID_HOME      = Join-Path $ToolchainRoot 'android-sdk'
$env:ANDROID_SDK_ROOT  = $env:ANDROID_HOME
$env:ANDROID_NDK_HOME  = Join-Path $env:ANDROID_HOME 'ndk\28.2.13676358'
$env:ANDROID_NDK_ROOT  = $env:ANDROID_NDK_HOME
$env:ANDROID_USER_HOME = Join-Path $ToolchainRoot 'android-user'
$env:GRADLE_USER_HOME  = Join-Path $ToolchainRoot 'gradle-home'
$env:VCPKG_DOWNLOADS   = Join-Path $ToolchainRoot 'vcpkg-android\downloads'
$env:VCPKG_DEFAULT_BINARY_CACHE = Join-Path $ToolchainRoot 'vcpkg-android\bincache'
$env:TEMP              = Join-Path $ToolchainRoot 'tmp'
$env:TMP               = $env:TEMP

$DirsToCreate = @(
    $ToolchainRoot,
    $env:FLUTTER_ROOT,
    $env:PUB_CACHE,
    $env:JAVA_HOME,
    $env:ANDROID_HOME,
    $env:ANDROID_USER_HOME,
    $env:GRADLE_USER_HOME,
    $env:VCPKG_DOWNLOADS,
    $env:VCPKG_DEFAULT_BINARY_CACHE,
    $env:TEMP
)

foreach ($dir in $DirsToCreate) {
    if (-not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
    }
}

$PrependPaths = @(
    (Join-Path $env:FLUTTER_ROOT 'bin'),
    (Join-Path $env:JAVA_HOME 'bin'),
    (Join-Path $env:ANDROID_HOME 'cmdline-tools\latest\bin'),
    (Join-Path $env:ANDROID_HOME 'platform-tools')
)

$ExistingParts = ($env:Path -split ';') | Where-Object {
    $_ -and ($PrependPaths -notcontains $_)
}
$env:Path = ($PrependPaths + $ExistingParts) -join ';'
