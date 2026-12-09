# Builds linux-x64 inside the photinox-native-linux docker image.
# Release artifact by default: same RELEASE=1 as the CI workflows, so the .so matches the
# package. Pass -DebugBuild to keep the assertions for local debugging.
# In Visual Studio Developer PowerShell:
# tools\build-linux.ps1
# PhotinoX.Native\tools\build-linux.ps1
# or
# cd tools
#  .\build-linux.ps1
param(
    [switch]$DebugBuild
)

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Resolve-Path (Join-Path $ScriptDir "..")
Set-Location $ProjectRoot

Write-Host "Building in: $ProjectRoot" -ForegroundColor Cyan

$MakeArgs = @('build-photino-linux-x64')
if (-not $DebugBuild) {
    $MakeArgs += 'RELEASE=1'
}

docker run --rm -it -v ${PWD}:/src -w /src photinox-native-linux make @MakeArgs

if ($LASTEXITCODE -eq 0) {
    Write-Host "Build successful!" -ForegroundColor Green
} else {
    Write-Host "Build failed!" -ForegroundColor Red
}
