param(
    [Parameter(Mandatory = $true)]
    [string]$PackageDir,

    [string]$ArchivePath = ""
)

$ErrorActionPreference = "Stop"
$packageDir = (Resolve-Path $PackageDir).Path
$launcher = Join-Path $packageDir "kiwix.exe"
$internalDir = Join-Path $packageDir "_internal"
$app = Join-Path $internalDir "kiwix-desktop.exe"
$readme = Join-Path $packageDir "README.txt"

function Format-WindowsArgument {
    param([string]$Value)

    if ($Value.Length -eq 0) {
        return '""'
    }
    if ($Value -notmatch '[\s"]') {
        return $Value
    }

    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append('"')
    $backslashes = 0
    foreach ($ch in $Value.ToCharArray()) {
        if ($ch -eq '\') {
            $backslashes++
        }
        elseif ($ch -eq '"') {
            [void]$sb.Append('\', $backslashes * 2 + 1)
            [void]$sb.Append('"')
            $backslashes = 0
        }
        else {
            if ($backslashes -gt 0) {
                [void]$sb.Append('\', $backslashes)
                $backslashes = 0
            }
            [void]$sb.Append($ch)
        }
    }
    if ($backslashes -gt 0) {
        [void]$sb.Append('\', $backslashes * 2)
    }
    [void]$sb.Append('"')
    return $sb.ToString()
}

function Get-PeDependency {
    param(
        [string]$BinaryPath,
        [string]$DumpbinPath
    )

    $lines = & $DumpbinPath "/nologo" "/dependents" $BinaryPath
    if ($LASTEXITCODE -ne 0) {
        throw "dumpbin failed for $BinaryPath with exit code $LASTEXITCODE"
    }

    $deps = @()
    $inDeps = $false
    foreach ($line in $lines) {
        if ($line -match '^\s*Image has the following dependencies:\s*$') {
            $inDeps = $true
            continue
        }
        if ($inDeps) {
            if ($line -match '^\s*(Summary|Image has the following delay load dependencies:)\s*$') {
                $inDeps = $false
                continue
            }
            $name = $line.Trim()
            if ($name -match '^.+\.dll$') {
                $deps += $name
            }
        }
    }
    return $deps
}

function Assert-PackageDependency {
    param(
        [string]$LauncherPath,
        [string]$AppPath,
        [string]$InternalPath,
        [string]$DumpbinPath
    )

    $crtPattern = '^(vcruntime|msvcp|concrt|vccorlib).+\.dll$'
    $apiSetPattern = '^(api-ms-win-|ext-ms-)'

    # Ensure launcher has no dependency on runtime DLLs inside _internal or VC++ CRT DLLs.
    $launcherDeps = Get-PeDependency -BinaryPath $LauncherPath -DumpbinPath $DumpbinPath
    foreach ($dep in $launcherDeps) {
        if ($dep -match $crtPattern -or $dep -match '^Qt6') {
            throw "Launcher kiwix.exe unexpectedly depends on $dep"
        }
    }

    # Recursively verify all non-system dependencies of _internal\kiwix-desktop.exe.
    $system32 = Join-Path $env:SystemRoot "System32"
    $queue = New-Object 'System.Collections.Generic.Queue[string]'
    $visited = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)
    $missing = New-Object 'System.Collections.Generic.List[string]'
    $queue.Enqueue($AppPath)

    while ($queue.Count -gt 0) {
        $current = $queue.Dequeue()
        if (-not $visited.Add($current)) {
            continue
        }
        foreach ($dep in (Get-PeDependency -BinaryPath $current -DumpbinPath $DumpbinPath)) {
            if ($dep -match $apiSetPattern) {
                continue
            }
            $localPath = Join-Path $InternalPath $dep
            if (Test-Path -LiteralPath $localPath) {
                $queue.Enqueue($localPath)
                continue
            }
            # Require VC++ CRT DLLs to be app-local rather than relying on System32.
            if ($dep -match $crtPattern) {
                $missing.Add("$dep (required by $(Split-Path -Leaf $current); must be app-local in _internal)")
                continue
            }
            if (Test-Path -LiteralPath (Join-Path $system32 $dep)) {
                continue
            }
            $missing.Add("$dep (required by $(Split-Path -Leaf $current))")
        }
    }

    if ($missing.Count -gt 0) {
        throw "Missing runtime dependencies in _internal:`n - $($missing -join "`n - ")"
    }
    Write-Output "Recursive PE dependency check passed ($($visited.Count) binaries checked)"
}

foreach ($path in @($launcher, $internalDir, $app, $readme)) {
    if (-not (Test-Path -LiteralPath $path)) {
        throw "Missing package item: $path"
    }
}

$rootDlls = Get-ChildItem -LiteralPath $packageDir -Filter "*.dll" -File -ErrorAction SilentlyContinue
if ($rootDlls.Count -gt 0) {
    throw "Runtime DLL(s) left beside kiwix.exe: $($rootDlls.Name -join ', ')"
}
foreach ($pluginDir in @("platforms", "imageformats", "styles", "iconengines", "tls")) {
    if (Test-Path -LiteralPath (Join-Path $packageDir $pluginDir)) {
        throw "Qt plugin directory '$pluginDir' was left beside kiwix.exe"
    }
}

foreach ($requiredCrt in @("vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll")) {
    if (-not (Test-Path -LiteralPath (Join-Path $internalDir $requiredCrt))) {
        throw "Missing app-local Visual C++ runtime DLL in _internal: $requiredCrt"
    }
}

$vcRedistInstallers = Get-ChildItem -LiteralPath $internalDir -Filter "vc_redist*.exe" -File -ErrorAction SilentlyContinue
if ($vcRedistInstallers.Count -gt 0) {
    throw "Unexpected unexecuted VC++ redistributable installer found in _internal: $($vcRedistInstallers.Name -join ', ')"
}

if (-not [string]::IsNullOrWhiteSpace($ArchivePath)) {
    if (-not (Test-Path -LiteralPath $ArchivePath)) {
        throw "Archive not found: $ArchivePath"
    }
    $extractDir = Join-Path $env:TEMP "kiwix-zip-check-$PID"
    try {
        if (Test-Path -LiteralPath $extractDir) {
            Remove-Item -LiteralPath $extractDir -Recurse -Force
        }
        Expand-Archive -LiteralPath $ArchivePath -DestinationPath $extractDir -Force
        foreach ($relPath in @("Kiwix\kiwix.exe", "Kiwix\README.txt", "Kiwix\_internal\kiwix-desktop.exe")) {
            if (-not (Test-Path -LiteralPath (Join-Path $extractDir $relPath))) {
                throw "Archive is missing expected entry: $relPath"
            }
        }
        Write-Output "Archive layout check passed: $ArchivePath"
    }
    finally {
        if (Test-Path -LiteralPath $extractDir) {
            Remove-Item -LiteralPath $extractDir -Recurse -Force
        }
    }
}

Write-Output "Windows package structure is valid"

$dumpbin = Get-Command "dumpbin.exe" -ErrorAction SilentlyContinue
if ($dumpbin) {
    Assert-PackageDependency -LauncherPath $launcher -AppPath $app `
        -InternalPath $internalDir -DumpbinPath $dumpbin.Source
}
else {
    Write-Warning "dumpbin.exe not found; skipping recursive PE dependency check"
}

# Smoke-test the real packaged application via the launcher with PATH stripped
# to System32/Windows so external Qt, OpenSSL, or build directories cannot satisfy DLLs.
$realStdout = Join-Path $env:TEMP "kiwix-real-stdout-$PID.txt"
$realStderr = Join-Path $env:TEMP "kiwix-real-stderr-$PID.txt"
$oldPath = $env:PATH
try {
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    $realProcess = Start-Process -FilePath $launcher -ArgumentList "--version" `
        -PassThru -NoNewWindow `
        -RedirectStandardOutput $realStdout `
        -RedirectStandardError $realStderr
    if (-not $realProcess.WaitForExit(30000)) {
        & taskkill.exe /T /F /PID $realProcess.Id | Out-Null
        if ($LASTEXITCODE -ne 0 -and -not $realProcess.HasExited) {
            try {
                $realProcess.Kill()
            }
            catch {
                Write-Warning "Failed to terminate timed-out launcher PID $($realProcess.Id): $_"
            }
        }
        $null = $realProcess.WaitForExit(5000)
        throw "Timed out waiting for packaged kiwix.exe --version"
    }
    if ($realProcess.ExitCode -ne 0) {
        $errText = if (Test-Path -LiteralPath $realStderr) { [System.IO.File]::ReadAllText($realStderr) } else { "" }
        throw "Packaged kiwix.exe --version failed with exit code $($realProcess.ExitCode). Stderr: $errText"
    }
    $versionOutput = if (Test-Path -LiteralPath $realStdout) { [System.IO.File]::ReadAllText($realStdout) } else { "" }
    if ([string]::IsNullOrWhiteSpace($versionOutput) -or $versionOutput -notmatch 'kiwix') {
        throw "Packaged kiwix.exe --version did not produce expected stdout output. Got: '$versionOutput'"
    }
    Write-Output "Real packaged app smoke test passed (kiwix.exe --version)"
}
finally {
    $env:PATH = $oldPath
    foreach ($tmp in @($realStdout, $realStderr)) {
        if (Test-Path -LiteralPath $tmp) {
            Remove-Item -LiteralPath $tmp -Force
        }
    }
}

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$testSource = Join-Path $scriptDir "windows-launcher-test.cpp"
$cl = Get-Command "cl.exe" -ErrorAction Stop
$fakeApp = Join-Path $internalDir "kiwix-desktop.exe"
$testObj = Join-Path $env:TEMP "kiwix-launcher-test-$PID.obj"
$testExe = Join-Path $env:TEMP "kiwix-launcher-test-$PID.exe"
$outputFile = Join-Path $env:TEMP "kiwix-launcher-test-output-$PID.txt"
$testStdout = Join-Path $env:TEMP "kiwix-launcher-test-stdout-$PID.txt"
$testStderr = Join-Path $env:TEMP "kiwix-launcher-test-stderr-$PID.txt"
$missingStderr = Join-Path $env:TEMP "kiwix-launcher-missing-stderr-$PID.txt"
$backupApp = Join-Path $env:TEMP "kiwix-desktop-original-$PID.exe"
$callerDir = Join-Path $env:TEMP "kiwix-launcher-caller-cwd-$PID"

New-Item -ItemType Directory -Force -Path $callerDir | Out-Null
Copy-Item -LiteralPath $fakeApp -Destination $backupApp -Force

$oldOutput = $env:KIWIX_LAUNCHER_TEST_OUTPUT
$oldStdoutVar = $env:KIWIX_LAUNCHER_TEST_STDOUT
$oldStderrVar = $env:KIWIX_LAUNCHER_TEST_STDERR

try {
    & $cl.Source "/nologo" "/O2" "/MT" "/DUNICODE" "/D_UNICODE" "/D_WIN32_WINNT=0x0600" `
        "/EHsc" "/W3" "/Fo$testObj" "/Fe$testExe" $testSource `
        "/link" "/SUBSYSTEM:WINDOWS" "shell32.lib"
    if ($LASTEXITCODE -ne 0) {
        throw "Launcher test application compilation failed with exit code $LASTEXITCODE"
    }
    Copy-Item -LiteralPath $testExe -Destination $fakeApp -Force

    # Test 1: Exact parsed argument forwarding & working directory preservation.
    $expectedArgs = @(
        "--single-instance-test",
        "C:\Kiwix test files\wikipedia portable.zim",
        'second ".zim" argument'
    )
    $quotedArgString = ($expectedArgs | ForEach-Object { Format-WindowsArgument $_ }) -join ' '

    $env:KIWIX_LAUNCHER_TEST_OUTPUT = $outputFile
    Remove-Item Env:KIWIX_LAUNCHER_TEST_STDOUT -ErrorAction SilentlyContinue
    Remove-Item Env:KIWIX_LAUNCHER_TEST_STDERR -ErrorAction SilentlyContinue

    $process = Start-Process -FilePath $launcher -ArgumentList $quotedArgString `
        -WorkingDirectory $callerDir -Wait -PassThru -NoNewWindow
    if ($process.ExitCode -ne 0) {
        throw "Launcher returned exit code $($process.ExitCode) during argument test"
    }
    if (-not (Test-Path -LiteralPath $outputFile)) {
        throw "Launcher did not start the application in _internal"
    }

    $lines = [System.IO.File]::ReadAllLines($outputFile, [System.Text.Encoding]::UTF8)
    $cwdLine = ($lines | Where-Object { $_.StartsWith('CWD=') } | Select-Object -First 1)
    if ($null -eq $cwdLine) {
        throw "Launcher test helper did not record CWD"
    }
    $recordedCwd = $cwdLine.Substring('CWD='.Length)
    $expectedCwd = (Resolve-Path -LiteralPath $callerDir).Path
    if (-not [string]::Equals($recordedCwd, $expectedCwd, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Launcher did not preserve caller working directory. Expected '$expectedCwd', got '$recordedCwd'"
    }

    $argcLine = ($lines | Where-Object { $_.StartsWith('ARGC=') } | Select-Object -First 1)
    if ($null -eq $argcLine) {
        throw "Launcher test helper did not record ARGC"
    }
    $argc = [int]$argcLine.Substring('ARGC='.Length)
    if ($argc -ne ($expectedArgs.Count + 1)) {
        throw "Unexpected argument count: expected $($expectedArgs.Count + 1), got $argc. Lines:`n$($lines -join "`n")"
    }

    $arg0Line = ($lines | Where-Object { $_.StartsWith('ARG[0]=') } | Select-Object -First 1)
    if ($null -eq $arg0Line) {
        throw "Missing ARG[0]= in launcher test output"
    }
    $arg0 = $arg0Line.Substring('ARG[0]='.Length)
    if (-not [string]::Equals($arg0, $app, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Unexpected ARG[0]: expected '$app', got '$arg0'"
    }
    for ($i = 0; $i -lt $expectedArgs.Count; $i++) {
        $prefix = "ARG[$($i + 1)]="
        $actual = ($lines | Where-Object { $_.StartsWith($prefix) } | Select-Object -First 1)
        if ($null -eq $actual) {
            throw "Missing $prefix in launcher test output"
        }
        $actualValue = $actual.Substring($prefix.Length)
        if ($actualValue -cne $expectedArgs[$i]) {
            throw "Argument mismatch at index $($i + 1): expected '$($expectedArgs[$i])', got '$actualValue'"
        }
    }
    Write-Output "Launcher preserved exact parsed arguments and caller working directory"

    # Test 2: Redirected stdout and stderr forwarding through the launcher.
    $stdoutMarker = "kiwix-stdout-marker-$PID"
    $stderrMarker = "kiwix-stderr-marker-$PID"
    Remove-Item Env:KIWIX_LAUNCHER_TEST_OUTPUT -ErrorAction SilentlyContinue
    $env:KIWIX_LAUNCHER_TEST_STDOUT = $stdoutMarker
    $env:KIWIX_LAUNCHER_TEST_STDERR = $stderrMarker

    $redirProcess = Start-Process -FilePath $launcher -ArgumentList "--console-test" `
        -WorkingDirectory $callerDir -Wait -PassThru -NoNewWindow `
        -RedirectStandardOutput $testStdout `
        -RedirectStandardError $testStderr
    if ($redirProcess.ExitCode -ne 0) {
        throw "Launcher returned exit code $($redirProcess.ExitCode) during redirected output test"
    }
    $gotStdout = [System.IO.File]::ReadAllText($testStdout, [System.Text.Encoding]::UTF8).Trim()
    $gotStderr = [System.IO.File]::ReadAllText($testStderr, [System.Text.Encoding]::UTF8).Trim()
    if ($gotStdout -cne $stdoutMarker) {
        throw "Launcher did not preserve redirected stdout. Expected '$stdoutMarker', got '$gotStdout'"
    }
    if ($gotStderr -cne $stderrMarker) {
        throw "Launcher did not preserve redirected stderr. Expected '$stderrMarker', got '$gotStderr'"
    }
    Write-Output "Launcher preserved redirected stdout and stderr"

    # Test 3: Clear error reporting (and non-zero exit code) when target exe is missing.
    Remove-Item -LiteralPath $fakeApp -Force
    $missingProcess = Start-Process -FilePath $launcher -Wait -PassThru -NoNewWindow `
        -RedirectStandardError $missingStderr
    if ($missingProcess.ExitCode -eq 0) {
        throw "Launcher unexpectedly succeeded when _internal\kiwix-desktop.exe was missing"
    }
    $missingErr = [System.IO.File]::ReadAllText($missingStderr, [System.Text.Encoding]::UTF8).Trim()
    if ([string]::IsNullOrWhiteSpace($missingErr)) {
        throw "Launcher exited silently when _internal\kiwix-desktop.exe was missing"
    }
    Write-Output "Launcher reported missing target executable cleanly"
}
finally {
    if ($null -eq $oldOutput) {
        Remove-Item Env:KIWIX_LAUNCHER_TEST_OUTPUT -ErrorAction SilentlyContinue
    } else {
        $env:KIWIX_LAUNCHER_TEST_OUTPUT = $oldOutput
    }
    if ($null -eq $oldStdoutVar) {
        Remove-Item Env:KIWIX_LAUNCHER_TEST_STDOUT -ErrorAction SilentlyContinue
    } else {
        $env:KIWIX_LAUNCHER_TEST_STDOUT = $oldStdoutVar
    }
    if ($null -eq $oldStderrVar) {
        Remove-Item Env:KIWIX_LAUNCHER_TEST_STDERR -ErrorAction SilentlyContinue
    } else {
        $env:KIWIX_LAUNCHER_TEST_STDERR = $oldStderrVar
    }
    if (Test-Path -LiteralPath $backupApp) {
        Copy-Item -LiteralPath $backupApp -Destination $fakeApp -Force
        Remove-Item -LiteralPath $backupApp -Force
    }
    foreach ($tmp in @($testObj, $testExe, $outputFile, $testStdout, $testStderr, $missingStderr)) {
        if (Test-Path -LiteralPath $tmp) {
            Remove-Item -LiteralPath $tmp -Force
        }
    }
    if (Test-Path -LiteralPath $callerDir) {
        Remove-Item -LiteralPath $callerDir -Recurse -Force
    }
}
