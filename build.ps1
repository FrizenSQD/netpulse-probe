[CmdletBinding()]
param(
    [ValidateSet("build", "test", "release", "clean")]
    [string]$Task = "build"
)

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
Push-Location $ProjectRoot

try {
    $CoreSources = @(
        "src/stats.c",
        "src/sparkline.c",
        "src/probe.c",
        "src/format.c",
        "src/cli.c"
    )
    $AppSources = $CoreSources + @("src/main.c")
    $TestSources = $CoreSources + @("tests/test_netpulse.c")

    $BaseFlags = @("-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", "-Iinclude")
    $Libs = @("-lws2_32", "-lm")

    switch ($Task) {
        "build" {
            Write-Host "[netpulse-probe] Building netpulse-probe.exe..."
            & gcc @BaseFlags @AppSources -o "netpulse-probe.exe" @Libs
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            Write-Host "[netpulse-probe] Build succeeded: netpulse-probe.exe"
        }
        "test" {
            Write-Host "[netpulse-probe] Compiling test suite..."
            & gcc @BaseFlags @TestSources -o "tests/test_netpulse.exe" @Libs
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            Write-Host "[netpulse-probe] Running test suite..."
            & ".\tests\test_netpulse.exe"
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
        "release" {
            $OutDir = Join-Path $ProjectRoot "release-artifacts"
            if (-not (Test-Path $OutDir)) {
                New-Item -ItemType Directory -Path $OutDir | Out-Null
            }
            $Artifact = Join-Path $OutDir "netpulse-probe-v1.0.0-windows-x64.exe"
            Write-Host "[netpulse-probe] Building stripped release binary..."
            & gcc -std=c17 -O2 -s -Wall -Wextra -Werror -Iinclude @AppSources -o $Artifact @Libs
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            $Size = (Get-Item $Artifact).Length
            Write-Host "[netpulse-probe] Release binary created: $Artifact ($Size bytes)"
        }
        "clean" {
            Remove-Item -Force -ErrorAction SilentlyContinue "netpulse-probe.exe", "tests/test_netpulse.exe"
            if (Test-Path "build") {
                Remove-Item -Recurse -Force "build"
            }
            Write-Host "[netpulse-probe] Cleaned build artifacts."
        }
    }
}
finally {
    Pop-Location
}
