<#
.SYNOPSIS
    LAIKA Launch's plugin - its PE set to 4 KB pages before ImageXex makes the XEX (laika_plugin.vcxproj runs it).
.DESCRIPTION
    The system's own modules (xbdm.xex) are built with 4 KB pages at a base in the system's range (0x9...); ImageXex
    refuses such a base with 64 KB pages ("IM1038: image base address is invalid"), and the Xbox linker leaves the
    section alignment at 64 KB whatever /ALIGN says. The sections, laid out every 64 KB, sit on 4 KB boundaries too:
    only the header's SectionAlignment changes.
#>
param([Parameter(Mandatory = $true)][string]$Path)
$ErrorActionPreference = 'Stop'
$b = [IO.File]::ReadAllBytes($Path)
$pe = [BitConverter]::ToInt32($b, 0x3C)
if ($b[$pe] -ne 0x50 -or $b[$pe + 1] -ne 0x45) { throw "$Path`: not a PE" }
$at = $pe + 24 + 32   # the optional header's SectionAlignment
if ([BitConverter]::ToInt32($b, $at) -ne 0x1000) {
    [BitConverter]::GetBytes([int]0x1000).CopyTo($b, $at)
    [IO.File]::WriteAllBytes($Path, $b)
}
Write-Output "page4k: $Path"
