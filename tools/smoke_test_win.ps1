# Installs the real installer, starts the installed app, types into real windows, then uninstalls.
# Intended for CI machines: it takes over the keyboard and replaces Inline's settings.
param([string]$BuildDir = "build")
$ErrorActionPreference = "Stop"
if (-not $env:CI) { throw "This test takes over the keyboard and overwrites Inline settings. CI only." }
$root = Split-Path -Parent $PSScriptRoot
$logs = New-Item -ItemType Directory -Force "$root/$BuildDir/smoke"
$setup = (Get-Item "$root/dist/Inline-*-Windows-Setup.exe").FullName
Start-Process $setup -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/LOG=$logs\install.log" -Wait
$app = "$env:LOCALAPPDATA\Programs\Inline\Inline.exe"
if (-not (Test-Path $app)) { throw "Installer did not install Inline.exe" }

New-Item -ItemType Directory -Force "$env:APPDATA\Inline" | Out-Null
'{"onboardingVersion": 3, "launchAtLogin": true}' | Set-Content "$env:APPDATA\Inline\config.json"
$p = Start-Process $app -ArgumentList "--background" -PassThru
Start-Sleep 8
if ($p.HasExited) { throw "Inline exited with code $($p.ExitCode)" }
$mb = [math]::Round((Get-Process -Id $p.Id).WorkingSet64 / 1MB)
Write-Host "Inline is running, working set $mb MB"

$env:INLINE_E2E_EXTERNAL = "1"
Push-Location "$root/$BuildDir"
& ./tests/e2e_typing.exe 2>&1 | Tee-Object "$logs/typing.log"
$code = $LASTEXITCODE
Pop-Location
if ($p.HasExited) { throw "Inline crashed during the typing test, code $($p.ExitCode)" }
# Upgrade in place while the app is running
Start-Process $setup -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/LOG=$logs\upgrade.log" -Wait
Start-Sleep 1
if (-not $p.HasExited) { throw "Upgrade did not stop the running copy" }
$p = Start-Process $app -ArgumentList "--background" -PassThru
Start-Sleep 8
if ($p.HasExited) { throw "Inline did not start after an upgrade, code $($p.ExitCode)" }
$run = (Get-ItemProperty "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" -ErrorAction SilentlyContinue).Inline
Write-Host "Start with Windows entry: $run"
$cpu0 = (Get-Process -Id $p.Id).TotalProcessorTime.TotalMilliseconds
Start-Sleep 10
$cpu = ((Get-Process -Id $p.Id).TotalProcessorTime.TotalMilliseconds - $cpu0) / 100
Write-Host ("Idle CPU over 10 s: {0:N2}% of one core" -f $cpu)
Copy-Item "$env:LOCALAPPDATA\Inline\Logs\*" $logs -ErrorAction SilentlyContinue

Start-Process "$env:LOCALAPPDATA\Programs\Inline\unins000.exe" -ArgumentList "/VERYSILENT" -Wait
Start-Sleep 3
if (Test-Path $app) { throw "Uninstall left Inline.exe behind" }
if ($code -ne 0) { throw "Typing test failed" }
