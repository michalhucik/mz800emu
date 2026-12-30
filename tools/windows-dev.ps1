[CmdletBinding()]
param(
    [ValidateSet('Configure', 'Build', 'Test', 'Run')]
    [string]$Action = 'Build',

    [ValidateSet('Debug', 'Release')]
    [string]$BuildType = 'Debug',

    [ValidateSet('mz800emu', 'mz1500emu', 'mz700emu-pal', 'mz700emu-ntsc', 'all')]
    [string]$Target = 'mz800emu',

    [string]$MsysRoot = 'C:\msys64'
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$toolchainRoot = Join-Path $MsysRoot 'ucrt64'
$toolchainRootCMake = $toolchainRoot.Replace('\', '/')
$toolchainBin = Join-Path $toolchainRoot 'bin'
$msysBin = Join-Path $MsysRoot 'usr\bin'
$cmake = Join-Path $toolchainBin 'cmake.exe'
$ninja = Join-Path $toolchainBin 'ninja.exe'
$gcc = Join-Path $toolchainBin 'gcc.exe'
$gxx = Join-Path $toolchainBin 'g++.exe'
$ctest = Join-Path $toolchainBin 'ctest.exe'
$buildDir = Join-Path $repoRoot 'build'

foreach ($requiredTool in @($cmake, $ninja, $gcc, $gxx, $ctest)) {
    if (-not (Test-Path -LiteralPath $requiredTool -PathType Leaf)) {
        throw "Missing MSYS2/UCRT64 tool: $requiredTool. Install the packages listed in docs/build_windows.md or pass -MsysRoot."
    }
}

# GCC launches cc1/as and the linked executables load UCRT64 DLLs by name.
# Native Windows processes therefore need a semicolon-separated PATH even
# when the build was started outside an MSYS2 UCRT64 terminal.
$env:PATH = "$toolchainBin;$msysBin;$env:PATH"
$env:CC = $gcc
$env:CXX = $gxx
$env:PKG_CONFIG_PATH = "$toolchainRootCMake/lib/pkgconfig;$toolchainRootCMake/share/pkgconfig"

function Invoke-Checked {
    param(
        [Parameter(Mandatory)]
        [string]$Command,
        [Parameter(ValueFromRemainingArguments)]
        [string[]]$Arguments
    )

    & $Command @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Command failed with exit code ${LASTEXITCODE}: $Command $($Arguments -join ' ')"
    }
}

function Invoke-Configure {
    $configureArguments = @(
        '-S', $repoRoot,
        '-B', $buildDir,
        '-G', 'Ninja',
        "-DCMAKE_BUILD_TYPE=$BuildType",
        "-DCMAKE_MAKE_PROGRAM=$ninja",
        "-DCMAKE_C_COMPILER=$gcc",
        "-DCMAKE_CXX_COMPILER=$gxx"
    )
    Invoke-Checked -Command $cmake -Arguments $configureArguments
}

function Invoke-Build {
    Invoke-Configure

    $buildArguments = @('--build', $buildDir, '--parallel')
    if ($Target -ne 'all') {
        $buildArguments += @('--target', $Target)
    }
    Invoke-Checked -Command $cmake -Arguments $buildArguments

    if ($Target -ne 'all') {
        $builtExecutable = Join-Path $buildDir "build-$Target\$Target.exe"
        if (Test-Path -LiteralPath $builtExecutable -PathType Leaf) {
            Copy-Item -LiteralPath $builtExecutable -Destination $repoRoot -Force
        }
    }
}

Push-Location $repoRoot
try {
    switch ($Action) {
        'Configure' {
            Invoke-Configure
        }
        'Build' {
            Invoke-Build
        }
        'Test' {
            $Target = 'all'
            Invoke-Build

            $mz800Executable = Join-Path $buildDir 'build-mz800emu\mz800emu.exe'
            Copy-Item -LiteralPath $mz800Executable -Destination $repoRoot -Force
            Invoke-Checked -Command $ctest -Arguments @('--test-dir', $buildDir, '--output-on-failure')
        }
        'Run' {
            if ($Target -eq 'all') {
                throw "Action Run requires one executable target, not 'all'."
            }
            Invoke-Build
            Invoke-Checked -Command (Join-Path $repoRoot "$Target.exe")
        }
    }
}
finally {
    Pop-Location
}
