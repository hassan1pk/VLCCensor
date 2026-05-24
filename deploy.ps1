# deploy.ps1 - one-step install of the censor plugin on a PC that has VLC 3.0.x.
#
# Does two things:
#   1. (user context)  writes the 4 required options into your per-user vlcrc
#   2. (elevated)      copies the matching DLL into VLC and refreshes its cache
#
# Auto-detects 32- vs 64-bit VLC and picks libcensor_plugin.dll /
# libcensor_plugin_x64.dll accordingly. VLC must be CLOSED (it rewrites vlcrc
# on exit, and the plugin cache can't be refreshed while it's running).
#
# Usage:  powershell -ExecutionPolicy Bypass -File deploy.ps1
#         powershell -ExecutionPolicy Bypass -File deploy.ps1 -NoConfig   # DLL only

param(
    [switch]$NoConfig,        # skip writing vlcrc settings
    [switch]$InstallPhase     # internal: the elevated DLL-copy phase
)
$ErrorActionPreference = 'Stop'

# --- locate VLC + choose the matching DLL -----------------------------------
function Find-Vlc {
    $cands = @(
        @{ Dir = 'C:\Program Files\VideoLAN\VLC';       Dll = 'x64\libcensor_plugin.dll'; Arch = '64-bit' },
        @{ Dir = 'C:\Program Files (x86)\VideoLAN\VLC'; Dll = 'x86\libcensor_plugin.dll'; Arch = '32-bit' }
    )
    foreach ($c in $cands) {
        if (Test-Path (Join-Path $c.Dir 'vlc.exe')) { return $c }
    }
    return $null
}

$vlc = Find-Vlc
if (-not $vlc) { throw "VLC not found in Program Files. Install VLC 3.0.x first." }
$src = Join-Path $PSScriptRoot ("build\" + $vlc.Dll)

# ---------------------------------------------------------------------------
# Elevated phase: copy the DLL + refresh the plugin cache, then exit.
# ---------------------------------------------------------------------------
if ($InstallPhase) {
    if (-not (Test-Path $src)) { throw "Missing DLL for $($vlc.Arch) VLC: $src" }
    $dest = Join-Path $vlc.Dir 'plugins\misc\libcensor_plugin.dll'
    Copy-Item $src $dest -Force
    & (Join-Path $vlc.Dir 'vlc-cache-gen.exe') (Join-Path $vlc.Dir 'plugins')
    Write-Host "Installed $($vlc.Dll) -> $dest and refreshed cache."
    Start-Sleep -Seconds 1
    exit
}

# ---------------------------------------------------------------------------
# User phase.
# ---------------------------------------------------------------------------
Write-Host "Detected $($vlc.Arch) VLC at $($vlc.Dir)"

if (Get-Process vlc -ErrorAction SilentlyContinue) {
    throw "VLC is running. Close it completely, then re-run this script."
}
if (-not (Test-Path $src)) {
    throw "No $($vlc.Arch) plugin built yet: $src`n" +
          "Build it first (build.sh for 32-bit, build64.sh for 64-bit)."
}

# 1. write the 4 options into the user's vlcrc (unless -NoConfig)
if (-not $NoConfig) {
    $rcDir = Join-Path $env:APPDATA 'vlc'
    $rc    = Join-Path $rcDir 'vlcrc'
    $want  = [ordered]@{
        'extraintf'    = 'censor_control'
        'video-filter' = 'censor_video'
        'audio-filter' = 'censor_audio'
        'sub-source'   = 'censor_overlay'
        'avcodec-hw'   = 'none'
    }

    if (-not (Test-Path $rcDir)) { New-Item -ItemType Directory -Path $rcDir | Out-Null }
    $lines = New-Object System.Collections.Generic.List[string]
    if (Test-Path $rc) { (Get-Content -LiteralPath $rc) | ForEach-Object { $lines.Add($_) } }

    foreach ($k in $want.Keys) {
        $v = $want[$k]
        $rx = '^\s*#?\s*' + [regex]::Escape($k) + '\s*='
        $hit = $false
        for ($i = 0; $i -lt $lines.Count; $i++) {
            if ($lines[$i] -match $rx) { $lines[$i] = "$k=$v"; $hit = $true; break }
        }
        if (-not $hit) { $lines.Add("$k=$v") }
    }

    $utf8 = New-Object System.Text.UTF8Encoding($false)   # no BOM (VLC dislikes it)
    [System.IO.File]::WriteAllLines($rc, $lines, $utf8)
    Write-Host "Updated vlcrc: $rc"
    $want.GetEnumerator() | ForEach-Object { Write-Host ("  {0}={1}" -f $_.Key, $_.Value) }
}

# 2. install the DLL (needs Administrator) - relaunch just this part elevated
Write-Host "Installing plugin (requesting Administrator)..."
$argList = "-ExecutionPolicy Bypass -NoProfile -File `"$PSCommandPath`" -InstallPhase"
$p = Start-Process powershell.exe $argList -Verb RunAs -PassThru -Wait
if ($p.ExitCode -ne 0) { throw "Elevated install step failed (exit $($p.ExitCode))." }

Write-Host ""
Write-Host "Done. Start VLC and play a video that has a matching .censor file."
Write-Host "Toggle live with Ctrl+Shift+X."
