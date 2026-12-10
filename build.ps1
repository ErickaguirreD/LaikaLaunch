<#
.SYNOPSIS
    Builds LAIKA Launch (Release | Xbox 360) with Visual Studio 2010 and the Xbox 360 SDK.
    Output: platform\xbox360\Release\laika_launch.xex
#>
$ErrorActionPreference = 'Stop'
$repo = $PSScriptRoot
$proj = Join-Path $repo 'platform\xbox360\laika_launch.vcxproj'
$built = Join-Path $repo 'platform\xbox360\Release\laika_launch.xex'
$vsTools = [Environment]::GetEnvironmentVariable('VS100COMNTOOLS', 'Machine')
if (-not $vsTools) { $vsTools = $env:VS100COMNTOOLS }
$vcvars = 'E:\tools\Visual Studio 10.0\VC\vcvarsall.bat'
if (-not (Test-Path $vcvars) -and $vsTools) { $vcvars = Join-Path $vsTools '..\..\VC\vcvarsall.bat' }
if (-not (Test-Path $vcvars)) { throw "Visual Studio 2010 (vcvarsall.bat) not found." }
$msbuild = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319\MSBuild.exe'
$log = Join-Path $env:TEMP 'laika_launch_build.log'
if (Test-Path $built) { Remove-Item -LiteralPath $built -Force }
cmd /c "`"$vcvars`" x86 >nul && `"$msbuild`" `"$proj`" /t:Build /p:Configuration=Release /p:Platform=`"Xbox 360`" /m /nologo /v:minimal /fl /flp:logfile=`"$log`";verbosity=normal"
if ($LASTEXITCODE -ne 0) { throw "Build failed (see $log)." }
if (-not (Test-Path $built)) { throw "No $built (see $log)." }
Get-Item $built | Select-Object Name, Length, LastWriteTime
