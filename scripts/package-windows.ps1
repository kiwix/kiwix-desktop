param(
    [Parameter(Mandatory = $true)]
    [string]$AppExe,

    [Parameter(Mandatory = $true)]
    [string]$OutDir,

    [string]$LauncherSource = "",
    [string]$ArchiveName = "Kiwix.zip",
    [string]$DepsBinDir = "",
    [string]$OpenSslDir = "C:\Program Files\OpenSSL",
    [string]$VcRedistDir = ""
)

$ErrorActionPreference = "Stop"
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path

if ([string]::IsNullOrWhiteSpace($LauncherSource)) {
    $LauncherSource = Join-Path $scriptDir "windows-launcher.cpp"
}

function Find-VcCrtDirectory {
    param(
        [string]$ExplicitRedistDir,
        [string]$ClPath
    )

    $candidates = @()
    if (-not [string]::IsNullOrWhiteSpace($ExplicitRedistDir)) {
        $candidates += $ExplicitRedistDir
    }
    if (-not [string]::IsNullOrWhiteSpace($env:VCToolsRedistDir)) {
        $candidates += $env:VCToolsRedistDir
    }

    foreach ($base in $candidates) {
        if (-not (Test-Path -LiteralPath $base)) {
            continue
        }
        $direct = Get-ChildItem -LiteralPath (Join-Path $base "x64") -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending |
            Select-Object -First 1
        if ($direct) {
            return $direct.FullName
        }
        if ((Split-Path -Leaf $base) -like "Microsoft.VC*.CRT") {
            return $base
        }
    }

    # Fallback: walk up from cl.exe to locate VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT
    if (-not [string]::IsNullOrWhiteSpace($ClPath)) {
        $dir = Split-Path -Parent $ClPath
        while ($dir -and (Split-Path -Leaf $dir) -ne "VC") {
            $parent = Split-Path -Parent $dir
            if ($parent -eq $dir) {
                $dir = $null
                break
            }
            $dir = $parent
        }
        if ($dir) {
            $redistRoot = Join-Path $dir "Redist\MSVC"
            if (Test-Path -LiteralPath $redistRoot) {
                $found = Get-ChildItem -LiteralPath $redistRoot -Directory -ErrorAction SilentlyContinue |
                    Sort-Object Name -Descending |
                    ForEach-Object {
                        Get-ChildItem -LiteralPath (Join-Path $_.FullName "x64") -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue |
                            Sort-Object Name -Descending
                    } |
                    Select-Object -First 1
                if ($found) {
                    return $found.FullName
                }
            }
        }
    }

    return $null
}

function Copy-RequiredOpenSslDlls {
    param(
        [string]$TargetDir,
        [string]$AppBinary,
        [string]$OpenSslRoot,
        [object]$DumpbinCommand
    )

    $searchDirs = @()
    if (-not [string]::IsNullOrWhiteSpace($OpenSslRoot) -and (Test-Path -LiteralPath $OpenSslRoot)) {
        $searchDirs += $OpenSslRoot
        $binSubdir = Join-Path $OpenSslRoot "bin"
        if (Test-Path -LiteralPath $binSubdir) {
            $searchDirs += $binSubdir
        }
    }

    $neededDlls = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)

    if ($DumpbinCommand) {
        $queue = New-Object 'System.Collections.Generic.Queue[string]'
        $visited = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)
        $queue.Enqueue($AppBinary)

        while ($queue.Count -gt 0) {
            $current = $queue.Dequeue()
            if (-not $visited.Add($current)) {
                continue
            }
            $lines = & $DumpbinCommand.Source "/nologo" "/dependents" $current
            if ($LASTEXITCODE -ne 0) {
                continue
            }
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
                    $dllName = $line.Trim()
                    if ($dllName -match '^.+\.dll$') {
                        if ($dllName -match '^(libcrypto|libssl).+\.dll$') {
                            [void]$neededDlls.Add($dllName)
                        }
                        $localDll = Join-Path $TargetDir $dllName
                        if (Test-Path -LiteralPath $localDll) {
                            $queue.Enqueue($localDll)
                        }
                    }
                }
            }
        }
    }

    # Always include the default OpenSSL DLLs used by kiwix-build when present
    # (Qt TLS plugins such as qopensslbackend.dll load them dynamically).
    foreach ($defaultDll in @("libcrypto-3-x64.dll", "libssl-3-x64.dll")) {
        foreach ($dir in $searchDirs) {
            if (Test-Path -LiteralPath (Join-Path $dir $defaultDll)) {
                [void]$neededDlls.Add($defaultDll)
                break
            }
        }
    }

    foreach ($dllName in $neededDlls) {
        $destPath = Join-Path $TargetDir $dllName
        if (Test-Path -LiteralPath $destPath) {
            continue
        }
        $sourcePath = $null
        foreach ($dir in $searchDirs) {
            $candidate = Join-Path $dir $dllName
            if (Test-Path -LiteralPath $candidate) {
                $sourcePath = $candidate
                break
            }
        }
        if (-not $sourcePath) {
            throw "Required OpenSSL runtime DLL '$dllName' was not found in '$OpenSslRoot'"
        }
        Copy-Item -LiteralPath $sourcePath -Destination $destPath -Force
        Write-Output "Bundled OpenSSL DLL: $dllName"
    }
}

$appExe = (Resolve-Path $AppExe).Path
$windeployqt = Get-Command "windeployqt.exe" -ErrorAction Stop
$cl = Get-Command "cl.exe" -ErrorAction Stop
$dumpbin = Get-Command "dumpbin.exe" -ErrorAction SilentlyContinue

$null = New-Item -ItemType Directory -Force -Path $OutDir
$outDir = (Resolve-Path $OutDir).Path
$packageDir = Join-Path $outDir "Kiwix"
$internalDir = Join-Path $packageDir "_internal"

if (Test-Path $packageDir) {
    Remove-Item -LiteralPath $packageDir -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $internalDir | Out-Null

$internalAppExe = Join-Path $internalDir "kiwix-desktop.exe"
Copy-Item -LiteralPath $appExe -Destination $internalAppExe

$appDirectory = Split-Path -Parent $appExe
Get-ChildItem -LiteralPath $appDirectory -Filter "*.dll" -File -ErrorAction SilentlyContinue |
    Copy-Item -Destination $internalDir -Force

if (-not [string]::IsNullOrWhiteSpace($DepsBinDir)) {
    if (-not (Test-Path -LiteralPath $DepsBinDir)) {
        throw "Dependency bin directory not found: $DepsBinDir"
    }
    Get-ChildItem -LiteralPath $DepsBinDir -Filter "*.dll" -File |
        Copy-Item -Destination $internalDir -Force
}

# Deploy Qt runtime files without vc_redist.x64.exe; app-local VC++ CRT DLLs
# are copied below so the portable archive runs without running an installer.
& $windeployqt.Source --release --no-compiler-runtime --dir $internalDir $internalAppExe
if ($LASTEXITCODE -ne 0) {
    throw "windeployqt failed with exit code $LASTEXITCODE"
}

$crtDir = Find-VcCrtDirectory -ExplicitRedistDir $VcRedistDir -ClPath $cl.Source
if (-not $crtDir) {
    throw "Could not locate Visual C++ x64 CRT redistributable directory. Run from a Visual Studio Developer shell or pass -VcRedistDir."
}
$crtDlls = Get-ChildItem -LiteralPath $crtDir -Filter "*.dll" -File
if ($crtDlls.Count -eq 0) {
    throw "No runtime DLLs found in Visual C++ CRT directory: $crtDir"
}
$crtDlls | Copy-Item -Destination $internalDir -Force
Write-Output "Bundled app-local VC++ CRT DLLs from: $crtDir"

Copy-RequiredOpenSslDlls -TargetDir $internalDir -AppBinary $internalAppExe `
    -OpenSslRoot $OpenSslDir -DumpbinCommand $dumpbin

$launcherExe = Join-Path $packageDir "kiwix.exe"
$launcherObjects = Join-Path $env:TEMP "kiwix-windows-launcher-$PID.obj"
try {
    # Link the launcher statically (/MT) so kiwix.exe has no external CRT DLL
    # dependency outside _internal on clean Windows machines.
    & $cl.Source "/nologo" "/O2" "/MT" "/DUNICODE" "/D_UNICODE" "/D_WIN32_WINNT=0x0600" `
        "/EHsc" "/W3" "/Fo$launcherObjects" "/Fe$launcherExe" $LauncherSource `
        "/link" "/SUBSYSTEM:WINDOWS" "user32.lib"
    if ($LASTEXITCODE -ne 0) {
        throw "Launcher compilation failed with exit code $LASTEXITCODE"
    }
}
finally {
    if (Test-Path -LiteralPath $launcherObjects) {
        Remove-Item -LiteralPath $launcherObjects -Force
    }
}

$readme = @"
Kiwix Desktop

Double-click kiwix.exe to start Kiwix.

Application files and runtime libraries are kept in the _internal directory.
"@
Set-Content -LiteralPath (Join-Path $packageDir "README.txt") -Value $readme -Encoding ASCII

$archivePath = Join-Path $outDir $ArchiveName
if (Test-Path $archivePath) {
    Remove-Item -LiteralPath $archivePath -Force
}
Compress-Archive -LiteralPath $packageDir -DestinationPath $archivePath -CompressionLevel Optimal

Write-Output "Packaged application: $packageDir"
Write-Output "Created archive: $archivePath"
