param([Parameter(Mandatory)][string]$Out,
      [Parameter(Mandatory)][string]$Ndk,
      [Parameter(Mandatory)][string]$CmakeRoot,
      [string]$GitBash = 'C:/Program Files/Git/bin/bash.exe')
$ErrorActionPreference = 'Stop'

function Run-Checked([string]$Program, [string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    & $Program @Arguments 2>&1 | ForEach-Object { $_.ToString() }
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}
function Unpack([string]$Name, [string]$Url, [string]$Hash, [string]$Folder,
                [string]$Ready, [string[]]$Members = @()) {
    $archive = "$Out/deps/$Name"
    if (!(Test-Path -LiteralPath $archive)) {
        Run-Checked curl.exe @('-fsSL', '--retry', '2', $Url, '-o', "$archive.download")
        Move-Item -LiteralPath "$archive.download" -Destination $archive
    }
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $Hash) {
        throw "$Name does not match the pinned SHA-256."
    }
    if (!(Test-Path -LiteralPath "$Folder/$Ready")) {
        New-Item -ItemType Directory -Force -Path $Folder | Out-Null
        Run-Checked tar.exe (@('-xf', $archive, '-C', $Folder) + $Members)
    }
}

$Out = (Resolve-Path $Out).Path.Replace('\','/')
$perl = Join-Path (Split-Path (Split-Path $GitBash)) 'usr/bin/perl.exe'
New-Item -ItemType Directory -Force -Path "$Out/ffmpeg","$Out/deps" | Out-Null
Unpack 'libaom-3.13.1.tar.gz' 'https://storage.googleapis.com/aom-releases/libaom-3.13.1.tar.gz' `
    '19E45A5A7192D690565229983DAD900E76B513A02306C12053FB9A262CBECA7D' "$Out/deps" 'libaom-3.13.1/aom/aom_encoder.h'
Unpack 'ffmpeg-8.1.3.tar.xz' 'https://ffmpeg.org/releases/ffmpeg-8.1.3.tar.xz' `
    '7138D28C96D9D3E3AF4EE3D8CAD72741F8FFB40DA90C1112235DEA3ECD3178A3' "$Out/deps" 'ffmpeg-8.1.3/configure'
$signature = (Get-FileHash "$PSScriptRoot/build_ffmpeg.sh").Hash + ' ' + (Get-FileHash "$Ndk/source.properties").Hash
$signature += ' ' + (Get-FileHash -LiteralPath $PSCommandPath).Hash
if ((Test-Path -LiteralPath "$Out/ffmpeg/ffmpeg-android") -and
        (Test-Path -LiteralPath "$Out/ffmpeg/build-id") -and
        (Get-Content -LiteralPath "$Out/ffmpeg/build-id" -Raw).Trim() -eq $signature) {
    return
}
Unpack 'make-4.4.1-2-x86_64.pkg.tar.zst' 'https://repo.msys2.org/msys/x86_64/make-4.4.1-2-x86_64.pkg.tar.zst' `
    '2408AF61717DAE87B00C855B132769A125C708907FC94A46BB16DAE076113E5C' "$Out/deps/gnu-make" 'usr/bin/make.exe' @('usr/bin/make.exe')
$pkgconf = 'mingw-w64-x86_64-pkgconf-1~2.5.1-1-any.pkg.tar.zst'
Unpack $pkgconf "https://repo.msys2.org/mingw/mingw64/$pkgconf" `
    '9FAEE63C5288908333AEAED390FD9B78B2C4C5DFB6D8F452E54DEA03938FC39A' "$Out/deps/pkgconf" 'mingw64/bin/pkgconf.exe'

$cmake = "$CmakeRoot/CMake/bin/cmake.exe"
$ninja = "$CmakeRoot/Ninja/ninja.exe"
$env:ROOD_MEDIA_NDK = "$Ndk/toolchains/llvm/prebuilt/windows-x86_64/bin"
Run-Checked $cmake @('-S', "$Out/deps/libaom-3.13.1", '-B', "$Out/aom-arm64", '-G', 'Ninja',
    "-DCMAKE_MAKE_PROGRAM=$ninja", "-DCMAKE_TOOLCHAIN_FILE=$Ndk/build/cmake/android.toolchain.cmake",
    '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=26', '-DCMAKE_BUILD_TYPE=Release',
    '-DCMAKE_POSITION_INDEPENDENT_CODE=ON', '-DAOM_TARGET_CPU=arm64',
    "-DCMAKE_ASM_COMPILER=$env:ROOD_MEDIA_NDK/clang.exe", '-DCMAKE_ASM_COMPILER_TARGET=aarch64-linux-android26',
    '-DENABLE_TESTS=OFF', '-DENABLE_EXAMPLES=OFF', '-DENABLE_DOCS=OFF', '-DENABLE_TOOLS=OFF',
    '-DCONFIG_AV1_DECODER=0', '-DCONFIG_AV1_HIGHBITDEPTH=0', "-DPERL_EXECUTABLE=$perl")
Run-Checked $ninja @('-C', "$Out/aom-arm64", '-j', '12', 'aom')
$env:ROOD_MEDIA_ROOT = $Out
$visualStudio = [IO.Path]::GetFullPath("$CmakeRoot/../../../../..")
& "$visualStudio/Common7/Tools/Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
Remove-Item -LiteralPath "$Out/ffmpeg/ffmpeg_g","$Out/ffmpeg/ffmpeg-android" -ErrorAction SilentlyContinue
Run-Checked $GitBash @((Join-Path $PSScriptRoot 'build_ffmpeg.sh'))
Set-Content -LiteralPath "$Out/ffmpeg/build-id" -Value $signature -Encoding ASCII
