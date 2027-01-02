# PowerShell equivalent of tests/run.sh. Works on Windows PowerShell 5.1 and
# PowerShell 7+ (Windows, Linux, macOS).
#
#   powershell -File tests\run.ps1

Set-StrictMode -Off
$ErrorActionPreference = 'Continue'
Set-Location (Join-Path $PSScriptRoot '..')
# Child processes (cuffc, g++) start in the .NET process directory, which Set-Location does not change.
[System.Environment]::CurrentDirectory = (Get-Location).Path

# CUFFC, CXX, UNIT_FLAGS and UNIT_JOBS work as they do in tests/run.sh: another cuffc build, another compiler,
# other flags for the unit tests, and how many of them are compiled at the same time.
$OnWindows = ($env:OS -eq 'Windows_NT')
$Bin = if ($env:CUFFC) { $env:CUFFC } elseif ($OnWindows) { '.\cuffc.exe' } else { './cuffc' }
if (Test-Path $Bin) { $Bin = (Resolve-Path $Bin).Path }
$Cxx = if ($env:CXX) { $env:CXX } else { 'g++' }
$UnitJobs = if ($env:UNIT_JOBS) { [int]$env:UNIT_JOBS } else { [Math]::Min(4, [Environment]::ProcessorCount) }
$UnitFlags = if ($env:UNIT_FLAGS) { @($env:UNIT_FLAGS -split '\s+' | Where-Object { $_ -ne '' }) } else { @('-O2') }
$Utf8 = New-Object System.Text.UTF8Encoding($false)
$script:Pass = 0
$script:Fail = 0
$script:FailedNames = New-Object System.Collections.Generic.List[string]

function Register-Failure {
    param([string]$Name)
    $script:Fail++
    $script:FailedNames.Add($Name)
}

function ConvertTo-ArgString {
    param([string[]]$Items)
    $quoted = foreach ($item in $Items) {
        if ($item.Length -eq 0) { '""' }
        elseif ($item -match '[\s"]') {
            $escaped = $item -replace '(\\*)"', '$1$1\"'
            $escaped = $escaped -replace '(\\+)$', '$1$1'
            '"' + $escaped + '"'
        }
        else { $item }
    }
    return ($quoted -join ' ')
}

# Runs a program with a timeout. Output is decoded as UTF-8 (cuffc prints UTF-8
# regardless of the console code page), stdin is closed so input() sees EOF, and
# line endings are normalized to LF so results match the .expected files.
function Invoke-Program {
    param(
        [string]$FilePath,
        [string[]]$Arguments = @(),
        [int]$TimeoutSeconds = 10,
        [string]$InputText = ''
    )
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $FilePath
    $psi.Arguments = ConvertTo-ArgString $Arguments
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.StandardOutputEncoding = $Utf8
    $psi.StandardErrorEncoding = $Utf8

    $proc = New-Object System.Diagnostics.Process
    $proc.StartInfo = $psi
    # The writer behind StandardInput writes its encoding's preamble when the process starts. Windows PowerShell 5.1
    # takes the console's input encoding, which on a UTF-8 console (code page 65001) has one, so a program would read a
    # BOM first; it is swapped for an encoding without one while the process starts. PowerShell 7 has
    # StandardInputEncoding for this.
    $noBom = New-Object System.Text.UTF8Encoding $false
    $consoleInput = $null
    if ($psi.PSObject.Properties.Name -contains 'StandardInputEncoding') {
        $psi.StandardInputEncoding = $noBom
    }
    else {
        try { $consoleInput = [Console]::InputEncoding; [Console]::InputEncoding = $noBom } catch { }
    }
    try {
        $null = $proc.Start()
    }
    catch {
        return [PSCustomObject]@{ Output = "could not start ${FilePath}: $($_.Exception.Message)"; ExitCode = 127 }
    }
    finally {
        if ($consoleInput) { try { [Console]::InputEncoding = $consoleInput } catch { } }
    }
    if ($InputText.Length -gt 0) {
        $bytes = $Utf8.GetBytes($InputText)
        $proc.StandardInput.BaseStream.Write($bytes, 0, $bytes.Length)
    }
    $proc.StandardInput.Close()
    $stdoutTask = $proc.StandardOutput.ReadToEndAsync()
    $stderrTask = $proc.StandardError.ReadToEndAsync()

    if (-not $proc.WaitForExit($TimeoutSeconds * 1000)) {
        try { $proc.Kill() } catch { }
        return [PSCustomObject]@{ Output = "(timed out after ${TimeoutSeconds}s)"; ExitCode = 124 }
    }
    $proc.WaitForExit()
    $text = ($stdoutTask.Result + $stderrTask.Result) -replace "`r`n", "`n"
    return [PSCustomObject]@{ Output = $text.TrimEnd("`n"); ExitCode = $proc.ExitCode }
}

function Read-Text {
    param([string]$Path)
    return ([System.IO.File]::ReadAllText((Resolve-Path $Path).Path, $Utf8) -replace "`r`n", "`n").TrimEnd("`n")
}

# The options that a test runs with, from its .args file.
function Get-ExtraArguments {
    param([string]$CuffFile)
    $argsFile = [System.IO.Path]::ChangeExtension($CuffFile, '.args')
    if (Test-Path $argsFile) {
        (Read-Text $argsFile) -split '\s+' | Where-Object { $_ -ne '' }
    }
}

function Invoke-SuccessCase {
    param([string]$CuffFile)
    $expected = [System.IO.Path]::ChangeExtension($CuffFile, '.expected')
    $r = Invoke-Program -FilePath $Bin -Arguments (@(Get-ExtraArguments $CuffFile) + @($CuffFile))
    if ($r.ExitCode -ne 0) {
        Write-Host "FAIL (exit $($r.ExitCode)): $CuffFile"
        Write-Host $r.Output
        Register-Failure $CuffFile
        return
    }
    if (-not (Test-Path $expected)) {
        Write-Host "FAIL (no $expected to compare with): $CuffFile"
        Register-Failure $CuffFile
        return
    }
    $want = Read-Text $expected
    if ($r.Output -cne $want) {
        Write-Host "FAIL (output mismatch): $CuffFile"
        Write-Host "--- expected ---"
        Write-Host $want
        Write-Host "--- actual ---"
        Write-Host $r.Output
        Register-Failure $CuffFile
        return
    }
    $script:Pass++
}

# Every one runs twice: the second time without the check before the run, which finds many of these mistakes first.
function Invoke-ErrorCase {
    param([string]$CuffFile)
    Invoke-ErrorCaseWith $CuffFile @()
    Invoke-ErrorCaseWith $CuffFile @('--no-check')
}

# .expected_code holds how it ends: the code of the first error reported (`E4-006`, and the exit status is then 1), or
# `exit 5` for a program that ends itself.
function Invoke-ErrorCaseWith {
    param([string]$CuffFile, [string[]]$Options)
    $codeFile = [System.IO.Path]::ChangeExtension($CuffFile, '.expected_code')
    $r = Invoke-Program -FilePath $Bin -Arguments (@(Get-ExtraArguments $CuffFile) + $Options + @($CuffFile))
    $ended = "exit $($r.ExitCode)"
    if ($r.ExitCode -eq 1 -and $r.Output -match '(?m)^ERROR: \[(E\d-\d+)\]') { $ended = $Matches[1] }
    $want = if (Test-Path $codeFile) { Read-Text $codeFile } else { "a code in $codeFile" }
    if ($ended -cne $want) {
        Write-Host "FAIL (expected $want, got $ended): $CuffFile $Options"
        Write-Host $r.Output
        Register-Failure $CuffFile
        return
    }
    $script:Pass++
}

if (-not (Test-Path $Bin)) {
    Write-Host "$Bin not found - build first (Windows: mingw32-make -f Makefile.win)"
    exit 1
}

Write-Host '== tests/unit (C++ unit tests) =='
$tmp = [System.IO.Path]::GetTempPath()
$unitDir = Join-Path $tmp ('cuff_unit_' + [System.Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $unitDir | Out-Null
$exeSuffix = if ($OnWindows) { '.exe' } else { '' }
$linkArgs = @('-pthread')
if ($OnWindows) { $linkArgs += @('-Wl,--stack,8388608', '-lws2_32') }
$sources = @(Get-ChildItem 'tests/unit/*.cpp' | Sort-Object Name)
# All are compiled first, a few at a time, and then run one after the other: a test that measures time has the machine
# for itself.
$waiting = New-Object System.Collections.Queue (, $sources)
$compiling = @()
$builds = @{}
while ($waiting.Count -gt 0 -or $compiling.Count -gt 0) {
    while ($waiting.Count -gt 0 -and $compiling.Count -lt $UnitJobs) {
        $src = $waiting.Dequeue()
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $Cxx
        $psi.Arguments = ConvertTo-ArgString (@('-std=c++17', '-Wall', '-Wextra') + $UnitFlags + @('-I.', $src.FullName, '-o', (Join-Path $unitDir ($src.BaseName + $exeSuffix))) + $linkArgs)
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $true
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        try {
            $proc = [System.Diagnostics.Process]::Start($psi)
            $compiling += [PSCustomObject]@{ Name = $src.Name; Process = $proc; Output = $proc.StandardOutput.ReadToEndAsync(); Errors = $proc.StandardError.ReadToEndAsync() }
        }
        catch { $builds[$src.Name] = [PSCustomObject]@{ Output = "could not start ${Cxx}: $($_.Exception.Message)"; ExitCode = 127 } }
    }
    Start-Sleep -Milliseconds 50
    foreach ($job in @($compiling | Where-Object { $_.Process.HasExited })) {
        $job.Process.WaitForExit()
        $builds[$job.Name] = [PSCustomObject]@{ Output = ($job.Output.Result + $job.Errors.Result); ExitCode = $job.Process.ExitCode }
    }
    $compiling = @($compiling | Where-Object { -not $builds.ContainsKey($_.Name) })
}
foreach ($src in $sources) {
    $unitBin = Join-Path $unitDir ($src.BaseName + $exeSuffix)
    $build = $builds[$src.Name]
    if ($build.ExitCode -ne 0) {
        Write-Host "FAIL (build): $($src.Name)"
        Write-Host $build.Output
        Register-Failure $src.Name
        continue
    }
    $run = Invoke-Program -FilePath $unitBin -TimeoutSeconds 120
    if ($run.ExitCode -eq 0) {
        $lines = $run.Output -split "`n"
        $lines | Where-Object { $_ -clike 'SKIP*' } | ForEach-Object { Write-Host "  $($src.Name): $_" }
        $last = $lines[-1]
        Write-Host "  $($src.Name): $last"
        $script:Pass++
    }
    else {
        Write-Host "FAIL: $($src.Name)"
        Write-Host $run.Output
        Register-Failure $src.Name
    }
}
Remove-Item -Recurse -Force $unitDir -ErrorAction SilentlyContinue

Write-Host '== tests/cases (output diff) =='
foreach ($f in (Get-ChildItem 'tests/cases' -Filter '*.cuff' -Recurse -File | Where-Object { $_.FullName -notmatch '[\\/]fixtures[\\/]' } | Sort-Object FullName)) { Invoke-SuccessCase $f.FullName }

Write-Host '== tests/errors (error code check) =='
foreach ($f in (Get-ChildItem 'tests/errors' -Filter '*.cuff' -Recurse -File | Where-Object { $_.FullName -notmatch '[\\/]fixtures[\\/]' } | Sort-Object FullName)) { Invoke-ErrorCase $f.FullName }

Write-Host '== examples (output diff) =='
foreach ($f in (Get-ChildItem 'examples/*.cuff' | Where-Object { $_.Name -match '^[0-9]' } | Sort-Object Name)) { Invoke-SuccessCase $f.FullName }

Write-Host '== examples/error_cases (error code check) =='
foreach ($f in (Get-ChildItem 'examples/error_cases/*.cuff' | Sort-Object Name)) { Invoke-ErrorCase $f.FullName }

Write-Host '== cuffc command line =='
# The same cases as in tests/run.sh.
function Invoke-CliCase {
    param([string]$Name, [int]$WantCode, [string]$WantText, [string[]]$Arguments, [string]$InputText = '')
    $r = Invoke-Program -FilePath $Bin -Arguments $Arguments -InputText $InputText
    if ($r.ExitCode -ne $WantCode -or -not $r.Output.Contains($WantText)) {
        Write-Host "FAIL (cuffc command line): ${Name}: exit $($r.ExitCode), wanted $WantCode and '$WantText'"
        Write-Host $r.Output
        Register-Failure "cuffc command line: $Name"
        return
    }
    $script:Pass++
}
$cliDir = Join-Path $tmp ('cuff_cli_' + [System.Guid]::NewGuid().ToString('N'))
$korean = Join-Path $cliDir ([string][char]0xD55C + [char]0xAE00 + ' ' + [char]0xD3F4 + [char]0xB354) # "한글 폴더", written so that the file's encoding does not matter
$null = New-Item -ItemType Directory -Path $korean -Force
$script = Join-Path $korean ([string][char]0xC2A4 + [char]0xD06C + [char]0xB9BD + [char]0xD2B8 + '.cuff') # "스크립트.cuff"
[System.IO.File]::WriteAllText($script, "print(`"ok`")`n", $Utf8)
$argsScript = Join-Path $cliDir 'args.cuff'
[System.IO.File]::WriteAllText($argsScript, "print(args())`nexit(length(args()))`n", $Utf8)
$inputScript = Join-Path $cliDir 'input.cuff'
[System.IO.File]::WriteAllText($inputScript, "print([input(), input()])`n", $Utf8)
$hangul = [string][char]0xD55C + [char]0xAE00 # "한글"
$none = Join-Path $cliDir 'none.cuff'
Invoke-CliCase 'a folder is not a script' 1 "Cannot open file '$cliDir'" @($cliDir)
Invoke-CliCase 'a file that is not there' 1 "Cannot open file '$none'" @($none)
Invoke-CliCase 'an empty file name' 1 "Cannot open file ''" @('')
Invoke-CliCase 'a name with Korean and a space' 0 'ok' @($script)
[System.IO.File]::WriteAllText((Join-Path $korean 'module.cuff'), "str NAME = `"imported`"`n", $Utf8)
$useScript = Join-Path $cliDir 'use.cuff'
[System.IO.File]::WriteAllText($useScript, "use module from `"./$(Split-Path -Leaf $korean)`"`nprint(module.NAME)`n", $Utf8)
Invoke-CliCase 'a module in a folder with a Korean name and a space' 0 'imported' @($useScript)
Invoke-CliCase 'the syntax tree of a variable of a module' 0 'Module(module)' @('--ast', $useScript)
$mainScript = Join-Path $korean 'main.cuff'
[System.IO.File]::WriteAllText($mainScript, "number level = 4`nuse back from .`n", $Utf8)
[System.IO.File]::WriteAllText((Join-Path $korean 'back.cuff'), "use main from .`nprint(`"level`", main.level)`n", $Utf8)
Invoke-CliCase 'a module that uses the program' 0 'level 4' @($mainScript)
Invoke-CliCase 'the bytecode of a variable of a module' 0 '; main.level' @('--bytecode', $mainScript)
Invoke-CliCase 'a file name after --' 0 'ok' @('--', $script)
Invoke-CliCase 'the script from stdin (-)' 0 'from stdin' @('-') 'print("from stdin")'
Invoke-CliCase 'an unknown option' 2 "unknown option '--nope'" @('--nope')
Invoke-CliCase 'arguments after the script, and exit()' 3 "[`"a b`", `"--nope`", `"$hangul`"]" @($argsScript, 'a b', '--nope', $hangul)
Invoke-CliCase 'arguments after - (stdin)' 0 '["x"]' @('-', 'x') 'print(args())'
Invoke-CliCase 'input() reads stdin as it was sent' 0 '["abc", "def"]' @($inputScript) "abc`ndef`n"
$readScript = Join-Path $korean 'read.cuff'
[System.IO.File]::WriteAllText($readScript, "use DLC:filesystem`nprint(file_read(`"$($argsScript.Replace('\', '/'))`"))`n", $Utf8)
Invoke-CliCase "a file outside the script's folder" 1 'E5-008' @($readScript)
Invoke-CliCase '--allow-read, given twice' 0 'print(args())' @('--allow-read', $korean, '--allow-read', $argsScript, $readScript)
Invoke-CliCase '--allow-read of what is not there' 2 'there is no file or folder' @('--allow-read', (Join-Path $cliDir 'none'), $argsScript)
Invoke-CliCase '--allow-write without a path' 2 '--allow-write requires a value' @('--allow-write')
Remove-Item -Recurse -Force $cliDir -ErrorAction SilentlyContinue

Write-Host ''
Write-Host "$($script:Pass) passed, $($script:Fail) failed"
if ($script:FailedNames.Count -gt 0) {
    Write-Host 'Failed:'
    foreach ($name in $script:FailedNames) { Write-Host "  $name" }
}
if ($script:Fail -eq 0) { exit 0 } else { exit 1 }
