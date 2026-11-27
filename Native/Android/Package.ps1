param([Parameter(Mandatory)][string]$Sdk,
      [Parameter(Mandatory)][string]$Jdk,
      [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference = 'Stop'
$env:JAVA_HOME = $Jdk
$tools = "$Sdk/build-tools/35.0.1"
$platform = "$Sdk/platforms/android-35/android.jar"
$pack = "$Out/package"
$sdl = "$Out/deps/SDL-release-3.4.16/android-project/app/src/main/java"
$ui = "$pack/assets/hd-ui"
New-Item -ItemType Directory -Force -Path $pack,"$pack/classes","$pack/lib/arm64-v8a",
    "$pack/assets/licenses",$ui | Out-Null
function Run-Checked([string]$Program, [string[]]$Arguments) {
    $ErrorActionPreference = 'Continue'
    & $Program @Arguments 2>&1 | ForEach-Object { $_.ToString() }
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}
$hdZip = "$Out/hd-ui-v0.11.zip"
if (!(Test-Path -LiteralPath $hdZip)) {
    $url = 'https://github.com/diodiogod/vagrant-story-hd-dialogue-font/releases/download/v0.11-beta/vagrant-story-ui-art-v0.11-desktop.zip'
    Run-Checked curl.exe @('-fsSL','--retry','2',$url,'-o',"$hdZip.download")
    Move-Item -LiteralPath "$hdZip.download" -Destination $hdZip
}
if ((Get-FileHash -LiteralPath $hdZip -Algorithm SHA256).Hash -ne '4FCACAD3B6E319F3F80CEFDE9A1FB1282A16E78C540478B8727643D35162F3F0') {
    throw 'The HD Fonts + UI Art ZIP does not match the v0.11 beta release.'
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::OpenRead($hdZip)
$textureNames = @()
try {
    foreach ($entry in $archive.Entries) {
        if ($entry.FullName -match '^SLUS-01040/(replacements/texpage-STP4-[A-F0-9]{16}-[A-F0-9]{16}-64x256-\d+-\d+-\d+x\d+-P0-15\.png|ABOUT\.txt)$') {
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, "$ui/$($entry.Name)", $true)
            if ($entry.Name.EndsWith('.png')) { $textureNames += $entry.Name }
        }
    }
} finally { $archive.Dispose() }
if ($textureNames.Count -ne 178) { throw 'The HD UI archive is missing replacement textures.' }
$textureNames | Set-Content -Encoding ASCII "$ui/index.txt"
$sources = Get-ChildItem "$PSScriptRoot/app/src",$sdl -Filter '*.java' -Recurse -File
$sources | ForEach-Object { '"' + $_.FullName.Replace('\','/') + '"' } | Set-Content -Encoding ASCII "$pack/java-sources.txt"
Run-Checked "$Jdk/bin/javac.exe" @('-encoding','UTF-8','-source','8','-target','8','-classpath',$platform,'-d',"$pack/classes","@$pack/java-sources.txt")
Run-Checked "$Jdk/bin/jar.exe" @('cf',"$pack/classes.jar",'-C',"$pack/classes",'.')
Run-Checked "$tools/d8.bat" @('--min-api','26','--lib',$platform,'--output',$pack,"$pack/classes.jar")
$compiledResources = "$pack/compiled-resources.zip"
Run-Checked "$tools/aapt2.exe" @('compile','--dir',"$PSScriptRoot/app/res",'-o',$compiledResources)
Run-Checked "$tools/aapt2.exe" @('link','--manifest',"$PSScriptRoot/app/AndroidManifest.xml",'-I',$platform,'--min-sdk-version','26','--target-sdk-version','34','--debug-mode','-o',"$pack/unsigned.apk",$compiledResources)
Copy-Item -LiteralPath "$Out/cmake/librood.so" -Destination "$pack/lib/arm64-v8a/librood.so" -Force
Copy-Item -LiteralPath "$Out/ffmpeg/ffmpeg-android" -Destination "$pack/lib/arm64-v8a/libffmpeg.so" -Force
Copy-Item -LiteralPath "$Out/deps/ffmpeg-8.1.3/COPYING.LGPLv2.1" -Destination "$pack/assets/licenses/FFmpeg-LGPL-2.1.txt" -Force
Copy-Item -LiteralPath "$Out/deps/libaom-3.13.1/LICENSE" -Destination "$pack/assets/licenses/libaom.txt" -Force
Copy-Item -LiteralPath "$Out/deps/libaom-3.13.1/PATENTS" -Destination "$pack/assets/licenses/libaom-PATENTS.txt" -Force
$llvm = "$Sdk/ndk/29.0.14206865/toolchains/llvm/prebuilt/windows-x86_64/bin"
Run-Checked "$llvm/llvm-strip.exe" @('--strip-debug',"$pack/lib/arm64-v8a/librood.so")
# Explicit archive paths avoid Windows path separators in APK asset names.
$apkEntries = [IO.Compression.ZipFile]::Open("$pack/unsigned.apk", [IO.Compression.ZipArchiveMode]::Update)
try {
    $files = @('classes.dex', 'lib/arm64-v8a/librood.so', 'lib/arm64-v8a/libffmpeg.so',
        'assets/hd-ui/ABOUT.txt', 'assets/hd-ui/index.txt',
        'assets/licenses/FFmpeg-LGPL-2.1.txt', 'assets/licenses/libaom.txt', 'assets/licenses/libaom-PATENTS.txt')
    $files += $textureNames | ForEach-Object { "assets/hd-ui/$_" }
    foreach ($name in $files) {
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($apkEntries, "$pack/$name", $name) | Out-Null
    }
} finally { $apkEntries.Dispose() }
Run-Checked "$tools/zipalign.exe" @('-f','-P','16','4',"$pack/unsigned.apk","$pack/aligned.apk")
$key = "$Out/local-debug.keystore"
if (!(Test-Path $key)) {
    Run-Checked "$Jdk/bin/keytool.exe" @('-genkeypair','-keystore',$key,'-storepass','android','-keypass','android','-alias','androiddebugkey','-dname','CN=Android Debug,O=Android,C=US','-keyalg','RSA','-keysize','2048','-validity','10000')
}
$apk = "$Out/Rood-Double-debug.apk"
Run-Checked "$tools/apksigner.bat" @('sign','--ks',$key,'--ks-pass','pass:android','--key-pass','pass:android','--out',$apk,"$pack/aligned.apk")
Run-Checked "$tools/apksigner.bat" @('verify','--verbose',$apk)
Get-Item -LiteralPath $apk | Select-Object FullName,Length
