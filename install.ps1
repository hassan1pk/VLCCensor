# install.ps1 - install the censor plugin into VLC and refresh the plugin
# cache. Auto-elevates to Administrator (Program Files is protected).
$ErrorActionPreference = 'Stop'

$vlc = 'C:\Program Files (x86)\VideoLAN\VLC'
$src = Join-Path $PSScriptRoot 'build\x86\libcensor_plugin.dll'

if (-not (Test-Path $src)) { throw "Plugin not built yet: $src (run build.sh first)" }
if (-not (Test-Path $vlc)) { throw "VLC not found at $vlc" }

# elevate if needed
$admin = ([Security.Principal.WindowsPrincipal]`
    [Security.Principal.WindowsIdentity]::GetCurrent()`
    ).IsInRole([Security.Principal.WindowsBuiltinRole]::Administrator)
if (-not $admin) {
    Write-Host "Requesting Administrator rights..."
    Start-Process powershell.exe `
        "-ExecutionPolicy Bypass -NoProfile -File `"$PSCommandPath`"" -Verb RunAs
    exit
}

$dest = Join-Path $vlc 'plugins\misc\libcensor_plugin.dll'
Copy-Item $src $dest -Force
Write-Host "Copied -> $dest"

& (Join-Path $vlc 'vlc-cache-gen.exe') (Join-Path $vlc 'plugins')
Write-Host "Plugin cache refreshed. Done."
Write-Host ""
Write-Host "Next: enable it in VLC (see README.md):"
Write-Host "  - Tools > Preferences > Show settings: All"
Write-Host "  - Interface > Main interfaces: add 'censor_control' to extra interface modules"
Write-Host "  - Video > Filters: tick the censor video filter"
Write-Host "  - Audio > Filters: tick the censor audio filter"
Read-Host "Press Enter to close"
