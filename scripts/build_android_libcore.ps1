<#
.SYNOPSIS
    Builds Android 16KB-aligned libcore.so for arm64-v8a and armeabi-v7a using
    NDK r28 and vcpkg strictly inside D:\microservices\AIMusicVid_KAARBIT\.toolchains\.
#>

$ErrorActionPreference = 'Stop'
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot 'android_env.ps1')

if (-not (Test-Path $env:ANDROID_NDK_HOME)) {
    throw "ANDROID_NDK_HOME not found at $($env:ANDROID_NDK_HOME)"
}

$VcpkgExe = $null
$VcpkgCandidates = @(
    $(if ($env:VCPKG_ROOT) { Join-Path $env:VCPKG_ROOT 'vcpkg.exe' }),
    'C:\Program Files\Microsoft Visual Studio\18\Community\VC\vcpkg\vcpkg.exe',
    'C:\Program Files\Microsoft Visual Studio\18\Professional\VC\vcpkg\vcpkg.exe',
    'C:\Program Files\Microsoft Visual Studio\18\Enterprise\VC\vcpkg\vcpkg.exe',
    'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\vcpkg\vcpkg.exe'
) | Where-Object { $_ }

foreach ($cand in $VcpkgCandidates) {
    if (Test-Path $cand) {
        $VcpkgExe = $cand
        break
    }
}
if (-not $VcpkgExe) {
    throw "vcpkg.exe not found; set VCPKG_ROOT or install Visual Studio vcpkg."
}

$VcpkgRoot = Split-Path -Parent $VcpkgExe
$env:VCPKG_ROOT = $VcpkgRoot

$VcpkgAndroidRoot = Join-Path $RepoRoot '.toolchains\vcpkg-android'
$InstalledDir = Join-Path $VcpkgAndroidRoot 'installed'
$BuildTreesDir = Join-Path $VcpkgAndroidRoot 'buildtrees'
$PackagesDir = Join-Path $VcpkgAndroidRoot 'packages'
$OverlayTriplets = Join-Path $RepoRoot 'libcore\android\triplets'
$ManifestRoot = Join-Path $RepoRoot 'libcore\android'
$NdkToolchain = Join-Path $env:ANDROID_NDK_HOME 'build\cmake\android.toolchain.cmake'

foreach ($d in @($VcpkgAndroidRoot, $InstalledDir, $BuildTreesDir, $PackagesDir)) {
    if (-not (Test-Path $d)) {
        New-Item -ItemType Directory -Path $d -Force | Out-Null
    }
}

$Targets = @(
    @{ Abi = 'arm64-v8a';   Triplet = 'arm64-android';    Extra = @() },
    @{ Abi = 'armeabi-v7a'; Triplet = 'arm-neon-android'; Extra = @('-DANDROID_ARM_NEON=TRUE') }
)

$LlvmReadelf = Join-Path $env:ANDROID_NDK_HOME 'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-readelf.exe'
$LlvmNm = Join-Path $env:ANDROID_NDK_HOME 'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-nm.exe'

foreach ($t in $Targets) {
    $abi = $t.Abi
    $triplet = $t.Triplet
    Write-Output "=== Installing vcpkg dependencies for $triplet ($abi) ==="
    & $VcpkgExe install `
        --triplet=$triplet `
        --x-manifest-root=$ManifestRoot `
        --x-install-root=$InstalledDir `
        --x-buildtrees-root=$BuildTreesDir `
        --x-packages-root=$PackagesDir `
        --overlay-triplets=$OverlayTriplets
    if ($LASTEXITCODE -ne 0) {
        throw "vcpkg install failed for $triplet"
    }

    $buildDir = Join-Path $RepoRoot "build\android-$abi"
    $installedDirUnix = $InstalledDir -replace '\\', '/'
    $prefixPath = (Join-Path $InstalledDir $triplet) -replace '\\', '/'
    $ndkToolchainUnix = $NdkToolchain -replace '\\', '/'

    Write-Output "=== Configuring CMake for $abi ==="
    $cmakeArgs = @(
        '-S', $RepoRoot,
        '-B', $buildDir,
        '-G', 'Ninja',
        "-DCMAKE_TOOLCHAIN_FILE=$ndkToolchainUnix",
        "-DANDROID_ABI=$abi",
        '-DANDROID_PLATFORM=android-24',
        '-DANDROID_STL=c++_static',
        '-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON',
        '-DCMAKE_BUILD_TYPE=Release',
        '-DKAARBIT_BUILD_LIBCORE_ONLY=ON',
        '-DKAARBIT_LIBCORE_SHARED=ON',
        "-D_VCPKG_INSTALLED_DIR=$installedDirUnix",
        "-DVCPKG_TARGET_TRIPLET=$triplet",
        "-DCMAKE_PREFIX_PATH=$prefixPath",
        "-DCMAKE_FIND_ROOT_PATH=$prefixPath",
        '-DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=BOTH'
    ) + $t.Extra

    & cmake @cmakeArgs
    if ($LASTEXITCODE -ne 0) {
        throw "CMake configure failed for $abi"
    }

    Write-Output "=== Building libcore.so for $abi ==="
    & cmake --build $buildDir --target libcore --parallel
    if ($LASTEXITCODE -ne 0) {
        throw "CMake build failed for $abi"
    }

    $builtSo = Join-Path $buildDir 'libcore\libcore.so'
    if (-not (Test-Path $builtSo)) {
        throw "Expected libcore.so not found at $builtSo"
    }

    $jniDir = Join-Path $RepoRoot "clients\flutter\android\app\src\main\jniLibs\$abi"
    if (-not (Test-Path $jniDir)) {
        New-Item -ItemType Directory -Path $jniDir -Force | Out-Null
    }
    $destSo = Join-Path $jniDir 'libcore.so'
    Copy-Item -Path $builtSo -Destination $destSo -Force
    Write-Output "Copied $destSo ($((Get-Item $destSo).Length) bytes)"

    Write-Output "=== Verifying 16KB ELF PT_LOAD alignment ($abi) ==="
    & $LlvmReadelf -l $destSo | Select-String 'LOAD'

    Write-Output "=== Verifying exported C ABI symbols ($abi) ==="
    & $LlvmNm -D --defined-only $destSo | Select-String 'core_(create|verify_watermark|buyer_pull_pack)'
}
