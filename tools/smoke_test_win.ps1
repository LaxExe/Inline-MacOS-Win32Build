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
'{"onboardingVersion": 3, "launchAtLogin": true, "learnFromUndo": false}' | Set-Content "$env:APPDATA\Inline\config.json"
$p = Start-Process $app -ArgumentList "--background" -PassThru
Start-Sleep 8
if ($p.HasExited) { throw "Inline exited with code $($p.ExitCode)" }
$mb = [math]::Round((Get-Process -Id $p.Id).WorkingSet64 / 1MB)
Write-Host "Inline is running, working set $mb MB"

$env:INLINE_E2E_EXTERNAL = "1"
Push-Location "$root/$BuildDir"
$code = 0
# learnFromUndo is off above because these tests undo the same words on purpose.
# Inline stops correcting a word once it has been undone twice, so each group gets a fresh session.
foreach ($group in "E2E.SoakMatches*", "E2E.*-*SoakMatches*:*SwitchingFields*", "E2E.SwitchingFields*", "RealApps.Edge*", "RealApps.Notepad*") {
    & ./tests/e2e_typing.exe "--gtest_filter=$group" 2>&1 | Tee-Object -Append "$logs/typing.log"
    if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE }
    if ($p.HasExited) { throw "Inline crashed during the typing test, code $($p.ExitCode)" }
    Stop-Process -Id $p.Id -Force
    $p.WaitForExit()
    $p = Start-Process $app -ArgumentList "--background" -PassThru
    Start-Sleep 5
}
Pop-Location
# Upgrade in place while the app is running
Start-Process $setup -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/LOG=$logs\upgrade.log" -Wait
Start-Sleep 1
if (-not $p.HasExited) { throw "Upgrade did not stop the running copy" }
$p = Start-Process $app -ArgumentList "--background" -PassThru
Start-Sleep 8
if ($p.HasExited) { throw "Inline did not start after an upgrade, code $($p.ExitCode)" }
$mem = [math]::Round((Get-Process -Id $p.Id).PrivateMemorySize64 / 1MB)
Write-Host "Private memory $mem MB"
$run = (Get-ItemProperty "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" -ErrorAction SilentlyContinue).Inline
Write-Host "Start with Windows entry: $run"
if (-not $run) { throw "Start with Windows was not registered" }
$cpu0 = (Get-Process -Id $p.Id).TotalProcessorTime.TotalMilliseconds
Start-Sleep 10
$cpu = ((Get-Process -Id $p.Id).TotalProcessorTime.TotalMilliseconds - $cpu0) / 100
Write-Host ("Idle CPU over 10 s: {0:N2}% of one core" -f $cpu)
Copy-Item "$env:LOCALAPPDATA\Inline\Logs\*" $logs -ErrorAction SilentlyContinue

# A copy started with --restarted waits for the old one to close
$second = Start-Process $app -ArgumentList "--background", "--restarted" -PassThru
Start-Sleep 2
Stop-Process -Id $p.Id -Force
Start-Sleep 7
if ($second.HasExited) { throw "The restarted copy did not take over" }

# First-run setup, as a new user sees it
Stop-Process -Id $second.Id -Force; Start-Sleep 1
$config = "$env:APPDATA\Inline\config.json"
Move-Item $config "$logs\config.saved.json" -Force
$first = Start-Process $app -PassThru
Start-Sleep 7
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$shot = New-Object System.Drawing.Bitmap $screen.Width, $screen.Height
[System.Drawing.Graphics]::FromImage($shot).CopyFromScreen(0, 0, 0, 0, $shot.Size)
$shot.Save("$logs\first-run.png")
if ($first.HasExited) { throw "Inline exited during first-run setup" }
Stop-Process -Id $first.Id -Force; Start-Sleep 1
Copy-Item "$logs\config.saved.json" $config -Force

function Wait-Gone($path) {
    for ($i = 0; $i -lt 60 -and (Test-Path $path); $i++) { Start-Sleep -Milliseconds 500 }
    if (Test-Path $path) { throw "Still there after uninstalling: $path" }
}
# Uninstalling keeps words and settings unless asked
Start-Process "$env:LOCALAPPDATA\Programs\Inline\unins000.exe" -ArgumentList "/VERYSILENT" -Wait
Wait-Gone $app
if (-not (Test-Path $config)) { throw "Uninstall deleted the user's settings without being asked" }
if ((Get-ItemProperty "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" -ErrorAction SilentlyContinue).Inline) { throw "Startup entry left behind" }
# Inline's own Uninstall button with "also delete my data"
Start-Process $setup -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES" -Wait
$own = Start-Process $app -ArgumentList "--uninstall", "--delete-data" -PassThru -Wait
if ($own.ExitCode -ne 0) { throw "Inline --uninstall failed" }
Wait-Gone $app
Wait-Gone "$env:APPDATA\Inline"
Wait-Gone "$env:LOCALAPPDATA\Inline"
Write-Host "Uninstall verified: data kept by default, removed when asked"
if ($code -ne 0) { throw "Typing test failed" }
