# Voice Rack setup: prerequisites, VB-Cable, Release build, Start Menu + Startup shortcuts.
# Run from the repo folder:  pwsh -ExecutionPolicy Bypass -File .\setup.ps1
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

function Refresh-Path {
    $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
}

function Winget-Install([string]$id, [string[]]$extra = @()) {
    Write-Host "Installing $id ..." -ForegroundColor Cyan
    winget install --id $id -e --silent --accept-package-agreements --accept-source-agreements @extra
    Refresh-Path
}

if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { throw 'winget is required (App Installer from the Microsoft Store).' }

# --- Git, CMake ---------------------------------------------------------------
if (Test-Path 'C:\Program Files\CMake\bin\cmake.exe') { $env:Path += ';C:\Program Files\CMake\bin' }
if (-not (Get-Command git -ErrorAction SilentlyContinue)) { Winget-Install 'Git.Git' }
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    Winget-Install 'Kitware.CMake'
    if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) { $env:Path += ';C:\Program Files\CMake\bin' }
}

# --- VS 2022 Build Tools, C++ workload -----------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
function Has-VS2022 {
    (Test-Path $vswhere) -and (& $vswhere -products * -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)
}
if (-not (Has-VS2022)) {
    Winget-Install 'Microsoft.VisualStudio.2022.BuildTools' @('--override', '--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended')
    if (-not (Has-VS2022)) { throw 'VS 2022 Build Tools C++ workload still missing. Approve the installer UAC prompt and re-run.' }
}

# --- VB-Audio Virtual Cable ---------------------------------------------------
$cable = Get-PnpDevice -Class AudioEndpoint -ErrorAction SilentlyContinue | Where-Object FriendlyName -like '*VB-Audio Virtual Cable*'
if (-not $cable) {
    $dir = Join-Path $env:TEMP 'VBCABLE'
    Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory $dir | Out-Null
    Invoke-WebRequest 'https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack45.zip' -OutFile "$dir\vbcable.zip" -UseBasicParsing
    Expand-Archive "$dir\vbcable.zip" -DestinationPath $dir -Force
    Start-Process "$dir\VBCABLE_Setup_x64.exe" -Verb RunAs -Wait
    Write-Host ''
    Write-Host 'VB-Cable installer launched. Click "Install Driver", approve it, then REBOOT.' -ForegroundColor Yellow
    Write-Host 'Voice Rack still builds now; it will find "CABLE Input" after the reboot.' -ForegroundColor Yellow
    Write-Host ''
}

# --- TDR Nova (EQ + de-esser slots, free) ----------------------------------------
$nova = 'C:\Program Files\Common Files\VST3\TDR Nova.vst3'
if (-not (Test-Path $nova)) {
    $dir = Join-Path $env:TEMP 'tdrnova-dl'
    Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory $dir | Out-Null
    Invoke-WebRequest 'https://www.tokyodawn.net/labs/Nova/2.2.3/TDR%20Nova%20(no%20installer).zip' -OutFile "$dir\nova.zip" -UseBasicParsing
    Expand-Archive "$dir\nova.zip" -DestinationPath "$dir\x" -Force
    $src = Get-ChildItem "$dir\x" -Recurse -Filter 'TDR Nova.vst3' | Where-Object FullName -match '\\VST3\\x64\\' | Select-Object -First 1
    if ((Get-AuthenticodeSignature $src.FullName).Status -ne 'Valid') { throw 'TDR Nova download is not validly signed' }
    Write-Host 'Installing TDR Nova into the VST3 folder (approve the UAC prompt)...' -ForegroundColor Cyan
    Start-Process pwsh -ArgumentList '-NoProfile', '-Command', "Copy-Item -LiteralPath '$($src.FullName)' -Destination '$nova' -Recurse -Force" -Verb RunAs -Wait
    if (-not (Test-Path $nova)) { throw 'TDR Nova install failed' }
}
# --- Build --------------------------------------------------------------------
Get-Process 'Voice Rack' -ErrorAction SilentlyContinue | Stop-Process -Force  # running exe is locked; linking would fail
cmake -S . -B build -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE) { throw 'CMake configure failed' }
cmake --build build --config Release --parallel
if ($LASTEXITCODE) { throw 'Build failed' }

$exe = Join-Path $PSScriptRoot 'build\VoiceRack_artefacts\Release\Voice Rack.exe'
if (-not (Test-Path $exe)) { throw "Build output not found: $exe" }

# --- Shortcuts ----------------------------------------------------------------
$shell = New-Object -ComObject WScript.Shell
function New-Shortcut([string]$path, [string]$arguments) {
    $s = $shell.CreateShortcut($path)
    $s.TargetPath = $exe
    $s.Arguments = $arguments
    $s.WorkingDirectory = Split-Path $exe
    $s.Save()
    Write-Host "Shortcut: $path"
}
New-Shortcut "$env:APPDATA\Microsoft\Windows\Start Menu\Programs\Voice Rack.lnk" ''
New-Shortcut "$env:APPDATA\Microsoft\Windows\Start Menu\Programs\Startup\Voice Rack.lnk" '--minimized'

# --- Claude skill (AI control via the local API) ---------------------------------
$skills = Join-Path $HOME '.claude\skills'
if (Test-Path (Split-Path $skills)) {
    New-Item -ItemType Directory $skills -Force | Out-Null
    Copy-Item (Join-Path $PSScriptRoot '.claude\skills\voice-rack') $skills -Recurse -Force
    Write-Host "Claude skill: $skills\voice-rack"
}
Write-Host "`nDone. Launch Voice Rack from the Start Menu. Built: $exe" -ForegroundColor Green
