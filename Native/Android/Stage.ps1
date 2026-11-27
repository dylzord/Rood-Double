param([string]$Destination = 'G:/Projects/Rood-Double', [string]$Apk = '', [switch]$RefreshReadme)
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot)
$path = [IO.Path]::GetFullPath($Destination)
if (Test-Path -LiteralPath $path) {
    $items = Get-ChildItem -LiteralPath $path -Force
    if ($items -and !(Test-Path -LiteralPath "$path/.rood-double-stage")) {
        throw "The destination already contains an unrelated project: $path"
    }
}
New-Item -ItemType Directory -Force -Path $path,"$path/Native" | Out-Null
Set-Content -LiteralPath "$path/.rood-double-stage" -Value 'Rood Double Android source stage'
foreach ($directory in @('Android','Content','Engine','Game')) {
    Copy-Item -LiteralPath "$root/Native/$directory" -Destination "$path/Native" -Recurse -Force
}
New-Item -ItemType Directory -Force -Path "$path/tools/render" | Out-Null
Copy-Item -LiteralPath "$root/tools/render/compile_shaders.py" -Destination "$path/tools/render" -Force
Copy-Item -LiteralPath "$root/LICENSE","$root/THIRD_PARTY.md" -Destination $path -Force
Copy-Item -LiteralPath "$PSScriptRoot/repository.gitignore" -Destination "$path/.gitignore" -Force
if ($RefreshReadme -or !(Test-Path -LiteralPath "$path/README.md")) {
    Copy-Item -LiteralPath "$PSScriptRoot/README.md" -Destination "$path/README.md" -Force
}
if ($Apk) {
    [xml]$manifest = Get-Content -LiteralPath "$PSScriptRoot/app/AndroidManifest.xml" -Raw
    $version = $manifest.DocumentElement.GetAttribute('versionName', 'http://schemas.android.com/apk/res/android')
    if ($version -notmatch '^\d+\.\d+\.\d+$') { throw "Invalid Android release version: $version" }
    $release = "$path/release/$version"
    $deps = Join-Path (Split-Path $Apk) 'deps'
    New-Item -ItemType Directory -Force -Path $release | Out-Null
    Copy-Item -LiteralPath "$deps/ffmpeg-8.1.3.tar.xz","$deps/libaom-3.13.1.tar.gz" -Destination $release -Force
    $releaseApk = Join-Path $release "Rood-Double-$version.apk"
    Copy-Item -LiteralPath $Apk -Destination $releaseApk -Force
    $checksum = Get-FileHash -LiteralPath $releaseApk -Algorithm SHA256
    Set-Content -LiteralPath "$release/SHA256SUMS.txt" -Encoding ASCII -Value "$($checksum.Hash.ToLowerInvariant())  Rood-Double-$version.apk"
    $checksum
}
Get-Item -LiteralPath $path | Select-Object FullName
