$ErrorActionPreference = "Stop"

$RootDir = $PSScriptRoot
$BuildDir = Join-Path $RootDir "build"
$BuildType = "RelWithDebInfo"
$RunTests = $true
$CleanBuild = $false
$QtDir = ""
$Generator = ""

function Show-Usage {
    Write-Host "Usage: .\build.ps1 [--clean] [--debug|--release] [--no-test] [--qt-dir <path>] [--generator <name>]"
}

# Parse CLI options (compatible with both build.sh and PowerShell flag styles)
for ($i = 0; $i -lt $args.Count; $i++) {
    $arg = [string]$args[$i]
    switch ($arg.ToLowerInvariant()) {
        { $_ -in @("--clean", "-clean") } {
            $CleanBuild = $true
        }
        { $_ -in @("--debug", "-debug") } {
            $BuildType = "Debug"
        }
        { $_ -in @("--release", "-release") } {
            $BuildType = "Release"
        }
        { $_ -in @("--no-test", "-notest") } {
            $RunTests = $false
        }
        { $_ -in @("--qt-dir", "-qtdir") } {
            if ($i + 1 -ge $args.Count) {
                Write-Error "[build] Missing value for $arg"
                exit 1
            }
            $i++
            $QtDir = [string]$args[$i]
        }
        { $_ -in @("--generator", "-g", "-generator") } {
            if ($i + 1 -ge $args.Count) {
                Write-Error "[build] Missing value for $arg"
                exit 1
            }
            $i++
            $Generator = [string]$args[$i]
        }
        { $_ -in @("-h", "--help", "-help") } {
            Show-Usage
            exit 0
        }
        default {
            Write-Host "Unknown option: $arg"
            Show-Usage
            exit 1
        }
    }
}

# Resolve Qt6 prefix: explicit flag -> env vars -> default install roots
function Resolve-QtPrefix {
    param([string]$ExplicitDir)

    if (-not [string]::IsNullOrWhiteSpace($ExplicitDir)) {
        if (-not (Test-Path $ExplicitDir)) {
            Write-Host "[build] Specified Qt directory not found: $ExplicitDir"
            exit 1
        }
        return (Resolve-Path $ExplicitDir).Path
    }

    foreach ($envName in @("QT6_DIR", "QTDIR")) {
        $envVal = [Environment]::GetEnvironmentVariable($envName)
        if (-not [string]::IsNullOrWhiteSpace($envVal) -and (Test-Path (Join-Path $envVal "lib\cmake\Qt6"))) {
            return (Resolve-Path $envVal).Path
        }
    }

    if (-not [string]::IsNullOrWhiteSpace($env:CMAKE_PREFIX_PATH)) {
        foreach ($entry in ($env:CMAKE_PREFIX_PATH -split ";")) {
            $trimmed = $entry.Trim()
            if (-not [string]::IsNullOrWhiteSpace($trimmed) -and (Test-Path (Join-Path $trimmed "lib\cmake\Qt6"))) {
                return (Resolve-Path $trimmed).Path
            }
        }
    }

    # Scan common Qt install directories, preferring highest version msvc2022_64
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
                $kitPath = Join-Path $verDir.FullName $preferredKits[$kitIndex]
                if (Test-Path (Join-Path $kitPath "lib\cmake\Qt6")) {
                    $candidates += [PSCustomObject]@{
                        Version = $parsedVer
                        KitRank = $kitIndex
                        Path    = $kitPath
                    }
                }
            }
        }
    }

    if ($candidates.Count -gt 0) {
        $best = $candidates |
            Sort-Object -Property @{ Expression = "KitRank"; Ascending = $true }, @{ Expression = "Version"; Ascending = $false } |
            Select-Object -First 1
        return $best.Path
    }

    return ""
}

# Locate cmake / ctest executable (with fallbacks for WinGet Links, standard install, and VS bundled CMake)
function Resolve-CMakeTool {
    param([string]$ToolName)

    $cmd = Get-Command $ToolName -ErrorAction SilentlyContinue
    if ($null -ne $cmd) {
        return $cmd.Source
    }

    $candidates = @(
        (Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Links\$ToolName.exe"),
        (Join-Path "C:\Program Files\CMake\bin" "$ToolName.exe")
    )

    foreach ($pf in @("C:\Program Files", "C:\Program Files (x86)")) {
        foreach ($edition in @("BuildTools", "Community", "Professional", "Enterprise")) {
            $candidates += Join-Path $pf "Microsoft Visual Studio\2022\$edition\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\$ToolName.exe"
        }
    }

    foreach ($candidate in $candidates) {
        if (-not [string]::IsNullOrWhiteSpace($candidate) -and (Test-Path $candidate)) {
            return $candidate
        }
    }

    Write-Host "[build] '$ToolName' not found in PATH. Please install CMake (>= 3.22) and reopen PowerShell."
    exit 1
}

$CMakeExe = Resolve-CMakeTool "cmake"
$CTestExe = Resolve-CMakeTool "ctest"
$QtPrefix = Resolve-QtPrefix -ExplicitDir $QtDir

if (-not [string]::IsNullOrWhiteSpace($QtPrefix)) {
    Write-Host "[build] Using Qt6: $QtPrefix"
    $QtBin = Join-Path $QtPrefix "bin"
    if (Test-Path $QtBin) {
        $env:PATH = "$QtBin;$env:PATH"
    }
}

if ($CleanBuild -and (Test-Path $BuildDir)) {
    Write-Host "[build] Cleaning $BuildDir..."
    Remove-Item -Path $BuildDir -Recurse -Force
}

Write-Host "[build] Configuring ($BuildType)..."
$ConfigureArgs = @(
    "-S", $RootDir,
    "-B", $BuildDir,
    "-DCMAKE_BUILD_TYPE=$BuildType"
)

if (-not [string]::IsNullOrWhiteSpace($Generator)) {
    $ConfigureArgs += @("-G", $Generator)
}

if (-not [string]::IsNullOrWhiteSpace($QtPrefix)) {
    $ConfigureArgs += "-DCMAKE_PREFIX_PATH=$QtPrefix"
}

& $CMakeExe @ConfigureArgs
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

Write-Host "[build] Compiling..."
& $CMakeExe --build $BuildDir --config $BuildType --parallel
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

if ($RunTests) {
    Write-Host "[build] Running unit tests..."
    & $CTestExe --test-dir $BuildDir -C $BuildType --output-on-failure
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
}

Write-Host "[build] Done."
