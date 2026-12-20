[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',
    [ValidateSet('x86', 'x64', 'arm64')]
    [string]$Architecture,
    [string]$Generator,
    [switch]$Benchmarks
)

$ErrorActionPreference = 'Stop'
$projectRoot = $PSScriptRoot

if ($env:OS -ne 'Windows_NT') {
    throw 'wasapi requires Windows.'
}

function Get-HostArchitecture {
    $architecture = $env:PROCESSOR_ARCHITEW6432
    if (-not $architecture) { $architecture = $env:PROCESSOR_ARCHITECTURE }
    if (-not $architecture) {
        $architecture = [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString()
    }
    switch -Regex ($architecture.ToLowerInvariant()) {
        '^(arm64|aarch64)$' { return 'arm64' }
        '^(amd64|x64|x86_64)$' { return 'x64' }
        '^(x86|i[3-6]86)$' { return 'x86' }
        default { throw "Unsupported host architecture: $architecture" }
    }
}

$hostArchitecture = Get-HostArchitecture
if (-not $Architecture) { $Architecture = $hostArchitecture }
$Architecture = $Architecture.ToLowerInvariant()
if (-not $Generator) { $Generator = 'Visual Studio 17 2022' }

$generatorArguments = @('-G', $Generator)
if ($Generator -like 'Visual Studio*') {
    $visualStudioArchitecture = switch ($Architecture) {
        'x86' { 'Win32' }
        'x64' { 'x64' }
        'arm64' { 'ARM64' }
    }
    $generatorArguments += @('-A', $visualStudioArchitecture)
} elseif ($Architecture -ne $hostArchitecture) {
    throw "Generator '$Generator' cannot target $Architecture from a $hostArchitecture host."
}

$buildFolder = "$Configuration-$Architecture"
$buildDirectory = Join-Path $projectRoot (Join-Path '.builds' $buildFolder)
$installDirectory = Join-Path (Join-Path $projectRoot '.dist') $buildFolder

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
        elseif ($Arguments[$index] -ieq '-G') { $requestedGenerator = $Arguments[$index + 1] }
        elseif ($Arguments[$index] -ieq '-A') { $requestedPlatform = $Arguments[$index + 1] }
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
    $generatorEntry = $cache | Where-Object { $_ -match '^CMAKE_GENERATOR:INTERNAL=' } | Select-Object -First 1
    $platformEntry = $cache | Where-Object { $_ -match '^CMAKE_GENERATOR_PLATFORM:INTERNAL=' } | Select-Object -First 1
    $cachedSource = if ($sourceEntry) { $sourceEntry -replace '^CMAKE_HOME_DIRECTORY:INTERNAL=', '' } else { '' }
    $cachedBuild = if ($buildEntry) { $buildEntry -replace '^CMAKE_CACHEFILE_DIR:INTERNAL=', '' } else { '' }
    $cachedGenerator = if ($generatorEntry) { $generatorEntry -replace '^CMAKE_GENERATOR:INTERNAL=', '' } else { '' }
    $cachedPlatform = if ($platformEntry) { $platformEntry -replace '^CMAKE_GENERATOR_PLATFORM:INTERNAL=', '' } else { '' }
    if (($cachedSource -and -not [string]::Equals([System.IO.Path]::GetFullPath($cachedSource).TrimEnd([char[]]@('\', '/')), $sourcePath, [StringComparison]::OrdinalIgnoreCase)) -or
        ($cachedBuild -and -not [string]::Equals([System.IO.Path]::GetFullPath($cachedBuild).TrimEnd([char[]]@('\', '/')), $buildPath, [StringComparison]::OrdinalIgnoreCase)) -or
        ($requestedGenerator -and $cachedGenerator -and -not [string]::Equals($requestedGenerator, $cachedGenerator, [StringComparison]::OrdinalIgnoreCase)) -or
        ($requestedPlatform -and $cachedPlatform -and -not [string]::Equals($requestedPlatform, $cachedPlatform, [StringComparison]::OrdinalIgnoreCase))) {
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
    Write-BuildLog -Message "wasapi build started; configuration=$Configuration; architecture=$Architecture; log=$logPath" -Level 'START' -Stage 'build'
    $configureArguments = $generatorArguments + @(
        '-S', $projectRoot,
        '-B', $buildDirectory,
        "-DCMAKE_INSTALL_PREFIX=$installDirectory",
        "-DWASAPI_ARCHITECTURE=$Architecture",
        '-DWASAPI_BUILD_EXAMPLES=ON',
        '-DWASAPI_BUILD_TESTS=ON',
        "-DWASAPI_BUILD_BENCHMARKS=$($Benchmarks.IsPresent)",
        '-DBUILD_TESTING=ON'
    )

    if ($Generator -notlike 'Visual Studio*' -and $Generator -notlike '*Multi-Config*') {
        $configureArguments += "-DCMAKE_BUILD_TYPE=$Configuration"
    }

    Invoke-LoggedCommand -FilePath 'cmake' -Arguments $configureArguments
    Invoke-LoggedCommand -FilePath 'cmake' -Arguments @(
        '--build', $buildDirectory,
        '--config', $Configuration,
        '--parallel'
    )
    $canRunTests = $true
    if ($hostArchitecture -eq 'x64') { $canRunTests = $Architecture -in @('x86', 'x64') }
    elseif ($hostArchitecture -eq 'x86') { $canRunTests = $Architecture -eq 'x86' }
    elseif ($hostArchitecture -eq 'arm64') { $canRunTests = $Architecture -in @('x86', 'x64', 'arm64') }
    if ($canRunTests) {
        Invoke-LoggedCommand -FilePath 'ctest' -Arguments @(
            '--test-dir', $buildDirectory,
            '-C', $Configuration,
            '--output-on-failure'
        )
    } else {
        Write-BuildLog -Message "Skipping test execution: $Architecture binaries cannot run on the $hostArchitecture host." -Level 'WARN ' -Stage 'test'
    }

    Invoke-LoggedCommand -FilePath 'cmake' -Arguments @(
        '--install', $buildDirectory,
        '--config', $Configuration,
        '--prefix', $installDirectory
    )

    $consumerSource = Join-Path $projectRoot 'tests\package-consumer'
    $consumerBuild = Join-Path $buildDirectory 'package-consumer'
    $consumerConfigure = $generatorArguments + @(
        '-S', $consumerSource,
        '-B', $consumerBuild,
        "-DCMAKE_PREFIX_PATH=$installDirectory"
    )
    if ($Generator -notlike 'Visual Studio*' -and $Generator -notlike '*Multi-Config*') {
        $consumerConfigure += "-DCMAKE_BUILD_TYPE=$Configuration"
    }
    Invoke-LoggedCommand -FilePath 'cmake' -Arguments $consumerConfigure -Stage 'package-test'
    Invoke-LoggedCommand -FilePath 'cmake' -Arguments @(
        '--build', $consumerBuild,
        '--config', $Configuration,
        '--parallel'
    ) -Stage 'package-test'
    if ($canRunTests) {
        Invoke-LoggedCommand -FilePath 'ctest' -Arguments @(
            '--test-dir', $consumerBuild,
            '-C', $Configuration,
            '--output-on-failure'
        ) -Stage 'package-test'
    }
    Invoke-LoggedCommand -FilePath 'cpack' -Arguments @(
        '--config', (Join-Path $buildDirectory 'CPackConfig.cmake'),
        '-C', $Configuration,
        '-B', $installDirectory
    ) -Stage 'package'

    Write-BuildLog -Message "Build, install, package-consumer checks, and packaging completed; target test execution was $canRunTests." -Level 'SUCCESS' -Stage 'build'
    exit 0
}
catch {
    Write-BuildLog -Message $_.Exception.Message -Level 'ERROR' -Stage $script:BuildStage
    Write-BuildLog -Message 'Build finished with failure [exit=1]' -Level 'FAILED' -Stage 'build'
    exit 1
}
