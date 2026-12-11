[CmdletBinding()]
param(
    [string]$Ndk = $env:ANDROID_NDK_HOME,
    [ValidateSet('arm64-v8a','armeabi-v7a','x86_64','x86')][string]$Abi = 'arm64-v8a',
    [ValidateRange(26,35)][int]$Api = 26,
    [ValidateSet('c++_shared','c++_static')][string]$Stl = 'c++_shared',
    [ValidateSet('Core','Sources','Plugin')][string]$Mode = 'Core',
    [string]$SatDumpInclude,
    [string]$SatDumpLibrary,
    [string]$SatDumpInterfaceLibrary,
    [string[]]$ExtraIncludes = @(),
    [string]$FftwInclude,
    [string]$FftwLibrary,
    [string]$CMake = 'cmake',
    [string]$Ninja = 'ninja',
    [ValidateRange(1,16)][int]$Jobs = 3
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$Ninja = (Get-Command $Ninja -ErrorAction Stop).Source
if (!$Ndk) { throw 'Set -Ndk to the exact NDK version directory (or ANDROID_NDK_HOME).' }
$toolchain = Join-Path $Ndk 'build/cmake/android.toolchain.cmake'
if (!(Test-Path $toolchain -PathType Leaf)) { throw "NDK toolchain missing: $toolchain" }
if ($Mode -ne 'Core' -and !(Test-Path "$SatDumpInclude/core/plugin.h" -PathType Leaf)) {
    throw 'Sources/Plugin mode requires -SatDumpInclude pointing to the matching SatDump SDK or src-core.'
}
if ($Mode -eq 'Plugin' -and (!(Test-Path $SatDumpLibrary -PathType Leaf) -or !($SatDumpLibrary.EndsWith('.so')))) {
    throw 'Plugin mode requires a real Android libsatdump_core.so for the selected ABI. Windows .lib/.dll cannot be used.'
}
if ([bool]$FftwInclude -ne [bool]$FftwLibrary) { throw 'Supply both -FftwInclude and -FftwLibrary, or neither.' }
$build = Join-Path $root "build/android-$Abi-$($Mode.ToLower())"
$tmp = Join-Path $root 'build/tmp'
New-Item -ItemType Directory -Force $tmp | Out-Null
$oldTemp = $env:TEMP; $oldTmp = $env:TMP; $oldTmpdir = $env:TMPDIR
try {
    $env:TEMP = $tmp; $env:TMP = $tmp; $env:TMPDIR = $tmp
    $argsList = @('-S', $root, '-B', $build, '-G', 'Ninja',
        "-DCMAKE_MAKE_PROGRAM=$Ninja", "-DCMAKE_TOOLCHAIN_FILE=$toolchain",
        "-DANDROID_ABI=$Abi", "-DANDROID_PLATFORM=android-$Api", "-DANDROID_STL=$Stl",
        '-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON', '-DCMAKE_BUILD_TYPE=Release',
        '-DBUILD_TESTING=ON', '-DEWAIB_BUILD_HOST_TEST=OFF',
        "-DEWAIB_BUILD_PLUGIN=$(if($Mode -eq 'Plugin'){'ON'}else{'OFF'})",
        "-DEWAIB_CHECK_PLUGIN_SOURCES=$(if($Mode -eq 'Sources'){'ON'}else{'OFF'})",
        "-DEWAIB_USE_FFTW=$(if($FftwLibrary){'ON'}else{'OFF'})")
    if ($Mode -ne 'Core') {
        $argsList += "-DSATDUMP_INCLUDE_DIR=$SatDumpInclude"
        $argsList += "-DSATDUMP_EXTRA_INCLUDE_DIRS=$($ExtraIncludes -join ';')"
    }
    if ($Mode -eq 'Plugin') {
        $argsList += "-DSATDUMP_CORE_LIBRARY=$SatDumpLibrary"
        $argsList += "-DSATDUMP_INTERFACE_LIBRARY=$SatDumpInterfaceLibrary"
    }
    if ($FftwLibrary) {
        $argsList += "-DFFTW3F_INCLUDE_DIR=$FftwInclude"
        $argsList += "-DFFTW3F_LIBRARY=$FftwLibrary"
    }
    & $CMake @argsList
    if ($LASTEXITCODE -ne 0) { throw "Android configure failed ($LASTEXITCODE)" }
    & $CMake --build $build --parallel $Jobs
    if ($LASTEXITCODE -ne 0) { throw "Android build failed ($LASTEXITCODE)" }
    Write-Host "Built $Abi / API $Api / $Mode at $build"
    if ($Mode -eq 'Plugin') { Write-Host 'Package the plugin with the matching SatDump APK native libraries and pipeline assets; see ANDROID.md.' }
    else { Write-Host 'This mode does not produce a loadable SatDump plugin. Android test executables must run on a matching device/emulator.' }
} finally {
    $env:TEMP = $oldTemp; $env:TMP = $oldTmp; $env:TMPDIR = $oldTmpdir
}
