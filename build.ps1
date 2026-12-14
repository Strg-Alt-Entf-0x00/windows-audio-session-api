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
$logPath = Join-Path $logDirectory "${timestamp}_build.log"
$collisionNumber = 1
while (Test-Path -LiteralPath $logPath) {
    $logPath = Join-Path $logDirectory (
        '{0}_build_{1:D2}.log' -f $timestamp, $collisionNumber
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
    '',
    $utf8NoBom
)

function Write-BuildLog {
    param(
        [string]$Message,
        [string]$Level = 'INFO ',
        [string]$Stage = $script:BuildStage
    )
    $now = [DateTimeOffset]::Now
    $line = '[' + $now.ToString('yyyy-MM-dd') + '] [' +
        $now.ToString('HH:mm:ss.fffzzz') + "] [$Level] [$Stage] $Message"
    Write-Host $Message
    [System.IO.File]::AppendAllText($logPath, $line + [Environment]::NewLine, $utf8NoBom)
}

function Repair-StaleCMakeCache {
    param([string[]]$Arguments, [string]$Stage)

    $buildPath = $null
    $sourcePath = $PSScriptRoot
    for ($index = 0; $index -lt ($Arguments.Count - 1); $index++) {
        if ($Arguments[$index] -ieq '-B') { $buildPath = $Arguments[$index + 1] }
        elseif ($Arguments[$index] -ieq '-S') { $sourcePath = $Arguments[$index + 1] }
    }
    if (-not $buildPath) { return }
    $buildPath = [System.IO.Path]::GetFullPath($buildPath).TrimEnd([char[]]@('\', '/'))
    $sourcePath = [System.IO.Path]::GetFullPath($sourcePath).TrimEnd([char[]]@('\', '/'))
    $projectPath = [System.IO.Path]::GetFullPath($PSScriptRoot).TrimEnd([char[]]@('\', '/'))
    if (-not $buildPath.StartsWith($projectPath + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to repair CMake cache outside the project: $buildPath"
    }
    $cachePath = Join-Path $buildPath 'CMakeCache.txt'
    if (-not (Test-Path -LiteralPath $cachePath -PathType Leaf)) { return }
    $cache = Get-Content -LiteralPath $cachePath -ErrorAction Stop
    $sourceEntry = $cache | Where-Object { $_ -match '^CMAKE_HOME_DIRECTORY:INTERNAL=' } | Select-Object -First 1
    $buildEntry = $cache | Where-Object { $_ -match '^CMAKE_CACHEFILE_DIR:INTERNAL=' } | Select-Object -First 1
    $cachedSource = if ($sourceEntry) { $sourceEntry -replace '^CMAKE_HOME_DIRECTORY:INTERNAL=', '' } else { '' }
    $cachedBuild = if ($buildEntry) { $buildEntry -replace '^CMAKE_CACHEFILE_DIR:INTERNAL=', '' } else { '' }
    if (($cachedSource -and [System.IO.Path]::GetFullPath($cachedSource).TrimEnd([char[]]@('\', '/')) -ne $sourcePath) -or
        ($cachedBuild -and [System.IO.Path]::GetFullPath($cachedBuild).TrimEnd([char[]]@('\', '/')) -ne $buildPath)) {
        Write-BuildLog -Message "Stale CMake cache detected; recreating generated build directory '$buildPath'." -Level 'WARN ' -Stage $Stage
        Remove-Item -LiteralPath $buildPath -Recurse -Force -ErrorAction Stop
    }
}

function Invoke-LoggedCommand {
    param(
        [string]$FilePath,
        [string[]]$Arguments,
        [string]$Stage
    )

    if (-not $Stage) {
        $Stage = if ($FilePath -match 'ctest') { 'test' }
            elseif ($FilePath -match 'cpack') { 'package' }
            elseif ($Arguments -contains '--install') { 'install' }
            elseif ($Arguments -contains '--build') { 'compile' }
            else { 'cmake' }
    }
    $script:BuildStage = $Stage
    if ([System.IO.Path]::GetFileNameWithoutExtension($FilePath) -ieq 'cmake' -and $Arguments -contains '-B') {
        Repair-StaleCMakeCache -Arguments $Arguments -Stage $Stage
    }
    Write-BuildLog -Message ('> {0} {1}' -f $FilePath, ($Arguments -join ' ')) -Stage $Stage
    $previousPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & $FilePath @Arguments 2>&1 | ForEach-Object {
            $line = [string]$_
            $level = 'INFO '
            if ($line -match '(?i)(CMake Error|fatal error|errors while running CTest|error [A-Z]+\d+)') {
                $level = 'ERROR'
            }
            elseif ($line -match '(?i)(CMake Warning|warning [A-Z]+\d+)') {
                $level = 'WARN '
            }
            Write-BuildLog -Message $line -Level $level -Stage $Stage
        }
        $commandExitCode = $LASTEXITCODE
    }
    finally {
        $ErrorActionPreference = $previousPreference
    }

    if ($commandExitCode -ne 0) {
        throw "$FilePath exited with code $commandExitCode."
    }
    Write-BuildLog -Message "Command completed successfully [exit=0]" -Level 'SUCCESS' -Stage $Stage
}

try {
    $script:BuildStage = 'build'
    Write-BuildLog -Message "windows-audio-session-api build started; configuration=$Configuration; log=$logPath" -Level 'START' -Stage 'build'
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

    Write-BuildLog -Message 'Build, tests, and installation completed successfully.' -Level 'SUCCESS' -Stage 'build'
    exit 0
}
catch {
    Write-BuildLog -Message $_.Exception.Message -Level 'ERROR' -Stage $script:BuildStage
    Write-BuildLog -Message 'Build finished with failure [exit=1]' -Level 'FAILED' -Stage 'build'
    exit 1
}
