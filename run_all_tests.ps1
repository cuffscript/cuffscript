# Builds cuffc, cuffsh and cufffmt and runs every test suite on Windows (docs/contributing/testing.md). Works in Windows
# PowerShell 5.1 and 7.
#   powershell -File run_all_tests.ps1 [engine] [coverage] [shell] [formatter] [sandbox] [patterns] [libraries] [check] [reference] [depth] [docs] [macos]      # no name: all of them
# $env:PYTHON names the Python to use; without it, .venv\Scripts\python.exe when it exists, then python.
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Suite)

$all = @('engine', 'coverage', 'shell', 'formatter', 'sandbox', 'patterns', 'libraries', 'check', 'reference', 'depth', 'docs', 'macos')
if (-not $Suite) { $Suite = $all }
foreach ($name in $Suite) {
    if ($all -notcontains $name) {
        Write-Host "unknown suite '$name' (the suites are: $($all -join ' '))"
        exit 2
    }
}
if ($env:OS -ne 'Windows_NT') {
    Write-Host 'This script is for Windows; use bash run_all_tests.sh here.'
    exit 2
}

Push-Location $PSScriptRoot
try {
    $python = $env:PYTHON
    if (-not $python) {
        $python = Join-Path $PSScriptRoot '.venv\Scripts\python.exe'
        if (-not (Test-Path $python)) { $python = 'python' }
    }
    if (-not (Get-Command $python -ErrorAction SilentlyContinue)) {
        Write-Host "$python not found (set PYTHON to a Python 3 interpreter)"
        exit 2
    }
    $shell = (Get-Process -Id $PID).Path

    Write-Host '== build =='
    & mingw32-make -f Makefile.win
    if ($LASTEXITCODE -eq 0) { & cmd /c 'cli\build.bat' }
    if ($LASTEXITCODE -eq 0) { & cmd /c 'formatter\build.bat' }
    if ($LASTEXITCODE -ne 0) {
        Write-Host 'the build failed, so nothing was tested'
        exit 1
    }

    $results = @()
    $failed = $false
    foreach ($name in $Suite) {
        Write-Host ''
        Write-Host "==== $name ===="
        $clock = [System.Diagnostics.Stopwatch]::StartNew()
        switch ($name) {
            'engine' { & $shell -NoProfile -ExecutionPolicy Bypass -File tests\run.ps1 }
            'coverage' { & $python tests\coverage.py }
            'shell' { & $shell -NoProfile -ExecutionPolicy Bypass -File cli\tests\run_tests.ps1 }
            'formatter' { & $python formatter\tests\run.py formatter\cufffmt.exe }
            'sandbox' { & $python tests\sandbox_fuzz.py .\cuffc.exe }
            'patterns' { & $python tests\regex_fuzz.py .\cuffc.exe }
            'libraries' { & $python tests\library_fuzz.py .\cuffc.exe }
            'check' { & $python tests\check_fuzz.py .\cuffc.exe }
            'reference' { & $python tests\reference_fuzz.py .\cuffc.exe }
            'depth' { & $python tests\depth.py .\cuffc.exe }
            'docs' { & $python tools\docs.py check --require-binaries }
            'macos' { & $python tests\macos\compile.py }
        }
        $word = switch ($LASTEXITCODE) { 0 { 'ok' } 77 { 'SKIPPED' } default { 'FAILED' } }
        if ($word -eq 'FAILED') { $failed = $true }
        $results += '{0,-10} {1,-8} {2,5:N0} s' -f $name, $word, $clock.Elapsed.TotalSeconds
    }

    Write-Host ''
    Write-Host '==== results ===='
    $results | ForEach-Object { Write-Host $_ }
    if ($failed) { exit 1 }
    exit 0
}
finally {
    Pop-Location
}
