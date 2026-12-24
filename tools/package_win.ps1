# Builds dist/Inline-v<version>-Windows-Setup.exe from a finished build.
param([string]$BuildDir = "build", [string]$Version = "1.15.0")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$gui = Join-Path $root "$BuildDir/gui"
$stage = Join-Path $root "$BuildDir/stage"
$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Force $stage, $dist | Out-Null

Copy-Item "$gui/Inline.exe" $stage -Force
Copy-Item "$gui/dictionaries" $stage -Recurse -Force
if (Test-Path "$gui/InlinePredictor.exe") {
    Copy-Item "$gui/InlinePredictor.exe" $stage -Force
    Copy-Item "$gui/models" $stage -Recurse -Force
}
& windeployqt --release --no-translations --no-system-d3d-compiler --no-opengl-sw --no-compiler-runtime "$stage/Inline.exe"
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed" }

# Ship the C++ runtime beside the app so nothing else has to be installed.
$crt = Get-ChildItem "$env:VCToolsRedistDir/x64" -Directory -Filter "Microsoft.VC*.CRT" | Select-Object -First 1
if (-not $crt) { throw "Visual C++ runtime not found; run from a Developer PowerShell" }
Copy-Item "$($crt.FullName)/*.dll" $stage -Force

$iscc = @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) {
    if (-not $env:CI) { throw "Install Inno Setup 6 from https://jrsoftware.org/isdl.php" }
    choco install innosetup --no-progress -y | Out-Null
    $iscc = "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe"
}
& $iscc /Qp "/DAppVersion=$Version" "/DStageDir=$stage" "/DOutDir=$dist" "/DRepoDir=$root" "$root/packaging/windows/inline.iss"
if ($LASTEXITCODE -ne 0) { throw "Installer build failed" }
Get-Item "$dist/Inline-v$Version-Windows-Setup.exe" | Select-Object Name, @{n = "MB"; e = { [math]::Round($_.Length / 1MB, 1) } }
