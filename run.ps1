$ErrorActionPreference = "Stop"

$RootDir = $PSScriptRoot
$ForceBuild = $false
$AppArgs = @()

function Show-Usage {
    Write-Host "Usage: .\run.ps1 [--build|-b] [app_args...]"
}

# Parse options; forward unknown arguments to RobotReplay.exe (matching run.sh)
$passThroughAll = $false
for ($i = 0; $i -lt $args.Count; $i++) {
    $arg = [string]$args[$i]
    if ($passThroughAll) {
        $AppArgs += $arg
        continue
    }

    switch ($arg.ToLowerInvariant()) {
        "--" {
            $passThroughAll = $true
        }
        { $_ -in @("--build", "-b", "-build") } {
            $ForceBuild = $true
        }
        { $_ -in @("-h", "--help", "-help") } {
            Show-Usage
            exit 0
        }
        default {
            $AppArgs += $arg
        }
    }
}

# Prepend Qt6 bin directory to PATH so Qt6 DLLs can be resolved at runtime
function Add-QtBinToPath {
    foreach ($envName in @("QT6_DIR", "QTDIR")) {
        $envVal = [Environment]::GetEnvironmentVariable($envName)
        if (-not [string]::IsNullOrWhiteSpace($envVal)) {
            $binDir = Join-Path $envVal "bin"
            if (Test-Path (Join-Path $binDir "Qt6Core.dll")) {
                $env:PATH = "$binDir;$env:PATH"
                return
            }
        }
    }

    if (-not [string]::IsNullOrWhiteSpace($env:CMAKE_PREFIX_PATH)) {
        foreach ($entry in ($env:CMAKE_PREFIX_PATH -split ";")) {
            $binDir = Join-Path ($entry.Trim()) "bin"
            if (Test-Path (Join-Path $binDir "Qt6Core.dll")) {
                $env:PATH = "$binDir;$env:PATH"
                return
            }
        }
    }

    # Reuse the Qt6 path recorded in CMakeCache.txt when available
    $cacheFile = Join-Path $RootDir "build\CMakeCache.txt"
    if (Test-Path $cacheFile) {
        $qtLine = Select-String -Path $cacheFile -Pattern '^Qt6_DIR:PATH=(.+)$' -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($null -ne $qtLine) {
            $qtCmakeDir = $qtLine.Matches[0].Groups[1].Value.Trim()
            if (-not [string]::IsNullOrWhiteSpace($qtCmakeDir)) {
                $qtPrefix = Split-Path (Split-Path (Split-Path $qtCmakeDir -Parent) -Parent) -Parent
                $binDir = Join-Path $qtPrefix "bin"
                if (Test-Path (Join-Path $binDir "Qt6Core.dll")) {
                    $env:PATH = "$binDir;$env:PATH"
                    return
                }
            }
        }
    }

    $preferredKits = @("msvc2022_64", "msvc2019_64", "mingw_64")
    $candidates = @()

    foreach ($qtRoot in @("C:\Qt", "D:\Qt")) {
        if (-not (Test-Path $qtRoot)) {
            continue
        }
        $verDirs = Get-ChildItem -Path $qtRoot -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match '^6\.\d+(\.\d+)?$' }
        foreach ($verDir in $verDirs) {
            try {
                $parsedVer = [version]$verDir.Name
            } catch {
                continue
            }
            for ($kitIndex = 0; $kitIndex -lt $preferredKits.Count; $kitIndex++) {
                $binDir = Join-Path (Join-Path $verDir.FullName $preferredKits[$kitIndex]) "bin"
                if (Test-Path (Join-Path $binDir "Qt6Core.dll")) {
                    $candidates += [PSCustomObject]@{
                        Version = $parsedVer
                        KitRank = $kitIndex
                        BinDir  = $binDir
                    }
                }
            }
        }
    }

    if ($candidates.Count -gt 0) {
        $best = $candidates |
            Sort-Object -Property @{ Expression = "KitRank"; Ascending = $true }, @{ Expression = "Version"; Ascending = $false } |
            Select-Object -First 1
        $env:PATH = "$($best.BinDir);$env:PATH"
    }
}

# Locate RobotReplay.exe for both Qt standard layout (build/<Config>/) and legacy subdir layout (build/src/app/<Config>/)
function Find-AppBinary {
    $candidates = @(
        (Join-Path $RootDir "build\RelWithDebInfo\RobotReplay.exe"),
        (Join-Path $RootDir "build\RobotReplay.exe"),
        (Join-Path $RootDir "build\Release\RobotReplay.exe"),
        (Join-Path $RootDir "build\Debug\RobotReplay.exe"),
        (Join-Path $RootDir "build\src\app\RelWithDebInfo\RobotReplay.exe"),
        (Join-Path $RootDir "build\src\app\RobotReplay.exe"),
        (Join-Path $RootDir "build\src\app\Release\RobotReplay.exe"),
        (Join-Path $RootDir "build\src\app\Debug\RobotReplay.exe")
    )

    foreach ($candidate in $candidates) {
        if (Test-Path $candidate) {
            return $candidate
        }
    }

    return ""
}

$AppBin = Find-AppBinary

if ($ForceBuild -or [string]::IsNullOrWhiteSpace($AppBin)) {
    & (Join-Path $RootDir "build.ps1") --no-test
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
    $AppBin = Find-AppBinary
}

if ([string]::IsNullOrWhiteSpace($AppBin)) {
    Write-Host "[run] RobotReplay.exe not found after build."
    exit 1
}

Add-QtBinToPath

Write-Host "[run] Launching $AppBin..."
if ($AppArgs.Count -gt 0) {
    & $AppBin @AppArgs
} else {
    & $AppBin
}
exit $LASTEXITCODE
