<#
.SYNOPSIS
    Interactive helper to generate an Android Play Store upload keystore OUTSIDE the
    repository and write clients/flutter/android/key.properties.
.USAGE
    Run interactively from PowerShell (not auto-executed):
        .\scripts\generate_android_keystore.ps1
#>

$ErrorActionPreference = 'Stop'

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot 'android_env.ps1')

$KeytoolExe = Join-Path $env:JAVA_HOME 'bin\keytool.exe'
if (-not (Test-Path -LiteralPath $KeytoolExe)) {
    $cmd = Get-Command keytool -ErrorAction SilentlyContinue
    if ($null -eq $cmd) {
        throw 'keytool.exe not found. Ensure .toolchains\jdk is installed or JAVA_HOME is set.'
    }
    $KeytoolExe = $cmd.Source
}

$DefaultKeystorePath = 'D:\kaarbit-keys\kaarbit-upload.jks'
$KeystoreInput = Read-Host "Keystore output path (must be OUTSIDE repo) [$DefaultKeystorePath]"
$KeystorePath = if ([string]::IsNullOrWhiteSpace($KeystoreInput)) { $DefaultKeystorePath } else { $KeystoreInput.Trim() }
$ResolvedKeystore = [System.IO.Path]::GetFullPath($KeystorePath)

if ($ResolvedKeystore.StartsWith($RepoRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to create keystore inside the git repository ($RepoRoot). Choose a path outside the repo."
}

$AliasInput = Read-Host 'Key alias [kaarbit-upload]'
$KeyAlias = if ([string]::IsNullOrWhiteSpace($AliasInput)) { 'kaarbit-upload' } else { $AliasInput.Trim() }

$StorePassSec = Read-Host 'Keystore password (min 6 chars)' -AsSecureString
$KeyPassSec = Read-Host 'Key password (min 6 chars, press Enter to match keystore password)' -AsSecureString

$StorePass = [System.Runtime.InteropServices.Marshal]::PtrToStringAuto(
    [System.Runtime.InteropServices.Marshal]::SecureStringToBSTR($StorePassSec)
)
$KeyPass = [System.Runtime.InteropServices.Marshal]::PtrToStringAuto(
    [System.Runtime.InteropServices.Marshal]::SecureStringToBSTR($KeyPassSec)
)
if ([string]::IsNullOrEmpty($KeyPass)) {
    $KeyPass = $StorePass
}
if ($StorePass.Length -lt 6 -or $KeyPass.Length -lt 6) {
    throw 'Keystore and key passwords must each be at least 6 characters.'
}

$CnInput = Read-Host 'Certificate CN (Common Name) [KAARBIT]'
$Cn = if ([string]::IsNullOrWhiteSpace($CnInput)) { 'KAARBIT' } else { $CnInput.Trim() }
$OrgInput = Read-Host 'Certificate O (Organization) [KAARBIT]'
$Org = if ([string]::IsNullOrWhiteSpace($OrgInput)) { 'KAARBIT' } else { $OrgInput.Trim() }
$CountryInput = Read-Host 'Certificate C (2-letter country code) [NG]'
$Country = if ([string]::IsNullOrWhiteSpace($CountryInput)) { 'NG' } else { $CountryInput.Trim().ToUpperInvariant() }

$ParentDir = Split-Path -Parent $ResolvedKeystore
if (-not (Test-Path -LiteralPath $ParentDir)) {
    New-Item -ItemType Directory -Path $ParentDir -Force | Out-Null
}

if (-not (Test-Path -LiteralPath $ResolvedKeystore)) {
    & $KeytoolExe -genkeypair -v `
        -keystore $ResolvedKeystore `
        -alias $KeyAlias `
        -keyalg RSA `
        -keysize 2048 `
        -validity 10000 `
        -storepass $StorePass `
        -keypass $KeyPass `
        -dname "CN=$Cn, OU=Mobile, O=$Org, L=Lagos, ST=Lagos, C=$Country"
    if ($LASTEXITCODE -ne 0) {
        throw "keytool failed with exit code $LASTEXITCODE"
    }
} else {
    Write-Host "Using existing keystore at $ResolvedKeystore"
}

$KeyPropsPath = Join-Path $RepoRoot 'clients\flutter\android\key.properties'
$EscapedStorePath = $ResolvedKeystore -replace '\\', '/'
$PropsContent = @"
storePassword=$StorePass
keyPassword=$KeyPass
keyAlias=$KeyAlias
storeFile=$EscapedStorePath
"@
Set-Content -LiteralPath $KeyPropsPath -Value $PropsContent -Encoding ASCII

Write-Host ''
Write-Host "Wrote $KeyPropsPath"
Write-Host 'REMINDER: Never commit .jks keystores or android/key.properties to git!'
