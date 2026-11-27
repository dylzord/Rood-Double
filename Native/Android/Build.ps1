param(
    [string]$Sdk = 'G:/Projects/Godot4/Toolchain/Android/Sdk',
    [string]$Jdk = 'G:/Projects/Godot4/Toolchain/Android/JDK/jdk-17.0.21.1+2',
    [string]$Downloads = (Join-Path $env:LOCALAPPDATA 'vcpkg/downloads'),
    [string]$CmakeRoot = 'C:/Program Files/Microsoft Visual Studio/18/Community/Common7/IDE/CommonExtensions/Microsoft/CMake',
    [string]$GitBash = 'C:/Program Files/Git/bin/bash.exe',
    [string]$Python = '',
    [string]$Out = '',
    [switch]$NativeOnly
)
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot)
if (!$Out) { $Out = Join-Path $root 'build/rood-android' }
if (!$Python) { $Python = Join-Path $root 'build/python312/python.exe' }
if (!(Test-Path $Python)) { $Python = 'python' }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Out = (Resolve-Path $Out).Path.Replace('\','/')
$ndk = "$Sdk/ndk/29.0.14206865"
$llvm = "$ndk/toolchains/llvm/prebuilt/windows-x86_64/bin"
$cmake = "$CmakeRoot/CMake/bin/cmake.exe"
$ninja = "$CmakeRoot/Ninja/ninja.exe"
$deps = "$Out/deps"
$env:Path = "$(Split-Path $ninja);$env:Path"
function Run-Checked([string]$Program, [string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    & $Program @Arguments 2>&1 | ForEach-Object { $_.ToString() }
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}
$archives = @{
    SDL = @('libsdl-org-SDL-release-3.4.16.tar.gz','SDL-release-3.4.16')
    JSON = @('nlohmann-json-v3.12.0.tar.gz','json-3.12.0')
    SFIZZ = @('sfizz-1.2.3.tar.gz','sfizz-1.2.3')
    WEBM = @('webmproject-libwebm-libwebm-1.0.0.32.tar.gz','libwebm-libwebm-1.0.0.32')
    DAV1D = @('videolan-dav1d-1.5.4.tar.gz','dav1d-1.5.4')
}
New-Item -ItemType Directory -Force -Path $deps | Out-Null
$defines = @()
foreach ($key in $archives.Keys) {
    $archive,$name = $archives[$key]
    if (!(Test-Path "$deps/$name")) { Run-Checked tar @('-xf',"$Downloads/$archive",'-C',$deps) }
    $defines += "-DROOD_$key=$deps/$name"
}
Run-Checked $Python @("$PSScriptRoot/prepare_sources.py","$root/Native","$Out/native")
$meson = "$Downloads/tools/meson-1.9.0-633807/meson.py"
@"
[binaries]
c = ['$llvm/clang.exe', '--target=aarch64-linux-android26']
ar = '$llvm/llvm-ar.exe'
strip = '$llvm/llvm-strip.exe'
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8-a'
endian = 'little'
"@ | Set-Content -Encoding ASCII "$Out/android.cross"
if (!(Test-Path "$Out/dav1d/build.ninja")) {
    Run-Checked $Python @($meson,'setup',"$Out/dav1d","$deps/dav1d-1.5.4",'--cross-file',"$Out/android.cross",'--default-library=static','--buildtype=release','-Denable_tools=false','-Denable_tests=false','-Db_staticpic=true')
}
Run-Checked $ninja @('-C',"$Out/dav1d")
Run-Checked $cmake (@('-S',$PSScriptRoot,'-B',"$Out/cmake",'-G','Ninja',"-DCMAKE_MAKE_PROGRAM=$ninja", "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake",'-DANDROID_ABI=arm64-v8a','-DANDROID_PLATFORM=26','-DANDROID_STL=c++_static','-DCMAKE_BUILD_TYPE=Release',"-DROOD_PYTHON=$Python", "-DROOD_NATIVE=$Out/native", "-DROOD_DAV1D_CONFIG=$Out/dav1d") + $defines)
Run-Checked $cmake @('--build',"$Out/cmake",'--target','rood','--parallel','12','--','-k','0')
if (!$NativeOnly) {
    & "$PSScriptRoot/BuildMediaTools.ps1" -Out $Out -Ndk $ndk -CmakeRoot $CmakeRoot -GitBash $GitBash
    & "$PSScriptRoot/Package.ps1" -Sdk $Sdk -Jdk $Jdk -Out $Out
}
