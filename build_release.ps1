<#
.SYNOPSIS
    Builds a LAIKA Launch release: release\default.xex, release\default.xex.sha1 (the updater checks it) and
    release\LAIKA Launch-<VERSION>.zip (the folder to copy to the console). The version is the VERSION file's.
#>
$ErrorActionPreference = 'Stop'
$repo = $PSScriptRoot
$version = (Get-Content (Join-Path $repo 'VERSION') -Raw).Trim()
$out = Join-Path $repo 'release'
$stage = Join-Path $out 'LAIKA Launch'
$xex = Join-Path $repo 'platform\xbox360\Release\laika_launch.xex'

& (Join-Path $repo 'build.ps1')

# LAUNCH's plugin (platform\xbox360\plugin): released beside it (the updater takes laika_plugin.xex + .sha1) and in the
# zip as laika_plugin.xex.avail - not active until LAUNCH's one question (or Ajustes) says so
$plugProj = Join-Path $repo 'platform\xbox360\plugin\laika_plugin.vcxproj'
$plugXex = Join-Path $repo 'platform\xbox360\plugin\Release\laika_plugin.xex'
$vsTools = [Environment]::GetEnvironmentVariable('VS100COMNTOOLS', 'Machine')
if (-not $vsTools) { $vsTools = $env:VS100COMNTOOLS }
$vcvars = 'E:\tools\Visual Studio 10.0\VC\vcvarsall.bat'
if (-not (Test-Path $vcvars) -and $vsTools) { $vcvars = Join-Path $vsTools '..\..\VC\vcvarsall.bat' }
$msbuild = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319\MSBuild.exe'
if (Test-Path $plugXex) { Remove-Item -LiteralPath $plugXex -Force }
cmd /c "`"$vcvars`" x86 >nul && `"$msbuild`" `"$plugProj`" /t:Build /p:Configuration=Release /p:Platform=`"Xbox 360`" /nologo /v:minimal"
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $plugXex)) { throw "The plugin did not build." }

if (Test-Path $out) { Remove-Item -LiteralPath $out -Recurse -Force }
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Item $xex (Join-Path $out 'default.xex')
$sha = (Get-FileHash -Algorithm SHA1 (Join-Path $out 'default.xex')).Hash.ToLower()
[IO.File]::WriteAllText((Join-Path $out 'default.xex.sha1'), "$sha  default.xex`n")
Copy-Item $plugXex (Join-Path $out 'laika_plugin.xex')
$plugSha = (Get-FileHash -Algorithm SHA1 $plugXex).Hash.ToLower()
[IO.File]::WriteAllText((Join-Path $out 'laika_plugin.xex.sha1'), "$plugSha  laika_plugin.xex`n")

Copy-Item $xex (Join-Path $stage 'default.xex')
Copy-Item $plugXex (Join-Path $stage 'laika_plugin.xex.avail')
Copy-Item (Join-Path $repo 'README.md'), (Join-Path $repo 'LICENSE'), (Join-Path $repo 'THIRD_PARTY.md') $stage
New-Item -ItemType Directory -Force (Join-Path $stage 'music') | Out-Null
Copy-Item (Join-Path $repo 'assets\music\laika_orbit.mp3') (Join-Path $stage 'music')

$zip = Join-Path $out "LAIKA Launch-$version.zip"
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($stage, $zip, [IO.Compression.CompressionLevel]::Optimal, $true)
Write-Output "LAIKA Launch $version"
Get-ChildItem $out -File | Select-Object Name, Length
Write-Output "SHA-1 $sha"
