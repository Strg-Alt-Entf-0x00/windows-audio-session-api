[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',
    [string]$Generator
)

$ErrorActionPreference = 'Stop'
$projectRoot = $PSScriptRoot
$buildFolder = $Configuration.ToLowerInvariant()
$buildDirectory = Join-Path $projectRoot (Join-Path '.builds' $buildFolder)
$installDirectory = Join-Path $projectRoot '.dist\install'
if ($Configuration -eq 'Debug') {
    $installDirectory = Join-Path $installDirectory 'debug'
}

$logDirectory = Join-Path $projectRoot '.logs'
$timestamp = Get-Date -Format 'yyyy-MM-dd_HH-mm-ss'
$logPath = Join-Path $logDirectory "${timestamp}_build_CPU.log"
$collisionNumber = 1
while (Test-Path -LiteralPath $logPath) {
    $logPath = Join-Path $logDirectory (
        '{0}_build_CPU_{1:D2}.log' -f $timestamp, $collisionNumber
    )
    $collisionNumber++
}
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)

New-Item -ItemType Directory -Force -Path @(
    $buildDirectory,
    $installDirectory,
    $logDirectory
) | Out-Null
[System.IO.File]::WriteAllText(
    $logPath,
    "windows-audio-session-api build: configuration=$Configuration`r`n",
    $utf8NoBom
)

function Write-BuildLog {
    param([string]$Message)

    Write-Host $Message
    [System.IO.File]::AppendAllText(
        $logPath,
        $Message + [Environment]::NewLine,
        $utf8NoBom
    )
}

function Invoke-LoggedCommand {
    param(
        [string]$FilePath,
        [string[]]$Arguments
    )

    Write-BuildLog ('> {0} {1}' -f $FilePath, ($Arguments -join ' '))
    $previousPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & $FilePath @Arguments 2>&1 | ForEach-Object {
            $line = [string]$_
            Write-Host $line
            [System.IO.File]::AppendAllText(
                $logPath,
                $line + [Environment]::NewLine,
                $utf8NoBom
            )
        }
        $commandExitCode = $LASTEXITCODE
    }
    finally {
        $ErrorActionPreference = $previousPreference
    }

    if ($commandExitCode -ne 0) {
        throw "$FilePath exited with code $commandExitCode."
    }
}

try {
    $configureArguments = @()
    if ($Generator) {
        $configureArguments += @('-G', $Generator)
    }
    $configureArguments += @(
        '-S', $projectRoot,
        '-B', $buildDirectory,
        "-DCMAKE_INSTALL_PREFIX=$installDirectory",
        '-DWASAPI_BUILD_EXAMPLES=ON',
        '-DWASAPI_BUILD_TESTS=ON'
    )

    Invoke-LoggedCommand -FilePath 'cmake' -Arguments $configureArguments
    Invoke-LoggedCommand -FilePath 'cmake' -Arguments @(
        '--build', $buildDirectory,
        '--config', $Configuration,
        '--parallel'
    )
    Invoke-LoggedCommand -FilePath 'ctest' -Arguments @(
        '--test-dir', $buildDirectory,
        '-C', $Configuration,
        '--output-on-failure'
    )
    Invoke-LoggedCommand -FilePath 'cmake' -Arguments @(
        '--install', $buildDirectory,
        '--config', $Configuration,
        '--prefix', $installDirectory
    )

    Write-BuildLog 'Build, tests, and installation completed successfully.'
    exit 0
}
catch {
    Write-BuildLog "ERROR: $_"
    exit 1
}
