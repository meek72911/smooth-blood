$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    if ($env:PROCESSOR_ARCHITECTURE -ne 'AMD64') { throw 'Windows x64 required.' }
    if (-not $env:LIB) { throw 'Start from the Visual Studio x64 Native Tools Command Prompt.' }
    Get-Command clang.exe -ErrorAction Stop | Out-Null
    Get-Command lld-link.exe -ErrorAction Stop | Out-Null
    $version = & blood.exe --version
    if ($LASTEXITCODE -ne 0 -or $version -notmatch '0\.0\.22') { throw 'Source pinned to Blood 0.0.22.' }
    $env:BLOOD_CPU='x86-64'
    & blood.exe check
    if ($LASTEXITCODE -ne 0) { throw 'Blood check failed' }
    & blood.exe build --release smoothblood.main -o SmoothBlood-preview.exe
    if ($LASTEXITCODE -ne 0) { throw 'Windows PE link failed' }
    if (!(Test-Path -LiteralPath SmoothBlood-preview.exe)) { throw 'Build produced no executable' }
    Get-FileHash -Algorithm SHA256 -LiteralPath SmoothBlood-preview.exe
    Write-Host 'Unsigned native preview. Actual Windows runtime validation required.'
} finally { Pop-Location }
