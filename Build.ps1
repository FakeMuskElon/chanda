param(
    [string] $QtRoot = (Join-Path $PSScriptRoot '.qt'),
    [switch] $Test,
    [string] $OutputDirectory,
    [switch] $Portable,
    [switch] $LocalOnly
)

$ErrorActionPreference = 'Stop'
$publishCommit = $null
if (-not $LocalOnly -and -not $PSBoundParameters.ContainsKey('OutputDirectory') -and
    -not $PSBoundParameters.ContainsKey('QtRoot') -and (Test-Path (Join-Path $PSScriptRoot '.git')) -and
    (Get-Command git -ErrorAction SilentlyContinue) -and
    ((git -C $PSScriptRoot remote) -contains 'origin') -and
    (git -C $PSScriptRoot remote get-url --push origin) -eq 'https://github.com/FakeMuskElon/chanda.git' -and
    (git -C $PSScriptRoot branch --show-current) -eq 'main') {
    if (git -C $PSScriptRoot status --porcelain) {
        Write-Output 'Local build. Commit the release changes and rebuild main to publish.'
    } else {
        $head = git -C $PSScriptRoot rev-parse HEAD
        $versionMatch = Select-String -LiteralPath (Join-Path $PSScriptRoot 'CMakeLists.txt') -Pattern '^project\(Chanda VERSION (\d+\.\d+\.\d+) '
        $versionTag = 'v' + $versionMatch.Matches[0].Groups[1].Value
        if ((git -C $PSScriptRoot tag --list $versionTag) -and (git -C $PSScriptRoot rev-list -1 $versionTag) -ne $head) {
            Write-Output 'Local build. Increment the project version to publish a new release.'
        } else {
            $publishCommit = $head
            $Test = $true
            $Portable = $true
        }
    }
}
if (-not $PSBoundParameters.ContainsKey('QtRoot') -and (Test-Path -LiteralPath (Join-Path $QtRoot 'msvc\lib\cmake\Qt6WebEngineWidgets'))) {
    $QtRoot = Join-Path $QtRoot 'msvc'
}
$qt = (Resolve-Path -LiteralPath $QtRoot).Path
$compiler = Join-Path $qt 'Tools\mingw1310_64\bin'
$webEngine = Test-Path -LiteralPath (Join-Path $qt 'lib\cmake\Qt6WebEngineWidgets\Qt6WebEngineWidgetsConfig.cmake')
$build = Join-Path $PSScriptRoot $(if ($webEngine) { 'build\msvc' } else { 'build\native' })
$desktop = [Environment]::GetFolderPath('DesktopDirectory')
if (-not $desktop) { throw 'Windows desktop directory was not found.' }
$oldPath = $env:PATH
$oldPlugins = $env:QT_PLUGIN_PATH
$compilerEnvironment = @{}

function New-PortableArchive {
    param([string] $InstallDirectory)

    $cache = Join-Path $build 'CMakeCache.txt'
    $version = Select-String -LiteralPath $cache -Pattern '^CMAKE_PROJECT_VERSION:STATIC=(\S+)$'
    if (-not $version) { throw 'Unable to read the application version from CMake.' }
    $version = $version.Matches[0].Groups[1].Value

    $exe = Join-Path $InstallDirectory 'bin\Chanda.exe'
    $header = [IO.BinaryReader]::new([IO.File]::OpenRead($exe))
    try {
        $header.BaseStream.Position = 0x3c
        $header.BaseStream.Position = $header.ReadUInt32()
        if ($header.ReadUInt32() -ne 0x4550) { throw 'Unexpected Windows executable format.' }
        $architecture = switch ($header.ReadUInt16()) {
            0x8664 { 'x64' }
            0xaa64 { 'arm64' }
            0x014c { 'x86' }
            default { throw 'Unknown Windows executable architecture.' }
        }
    } finally {
        $header.Dispose()
    }

    $archivePath = Join-Path $PSScriptRoot "dist\Chanda-$version-Windows-$architecture-portable.zip"
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $archivePath))
    $temporaryPath = "$archivePath.$([Guid]::NewGuid().ToString('N')).tmp"
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    try {
        $zip = [IO.Compression.ZipFile]::Open($temporaryPath, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($file in Get-ChildItem -LiteralPath $InstallDirectory -File -Recurse) {
                $relative = $file.FullName.Substring($InstallDirectory.Length + 1).Replace('\', '/')
                if ($relative -eq 'bin/qt.conf') { continue }
                if ($relative.StartsWith('bin/')) {
                    $relative = $relative.Substring(4)
                } elseif ($relative -notmatch '^(plugins/|translations/|share/Chanda/licenses/)') {
                    continue
                }
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $file.FullName, $relative)
            }
            $readme = Join-Path $PSScriptRoot 'windows\portable-readme.txt'
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $readme, 'README.txt')
            [void]$zip.CreateEntry('Chanda.portable')
            $config = [IO.StreamWriter]::new($zip.CreateEntry('qt.conf').Open())
            try {
                $config.WriteLine('[Paths]')
                $config.WriteLine('Prefix = .')
                $config.WriteLine('Binaries = .')
                $config.WriteLine('Plugins = plugins')
            } finally {
                $config.Dispose()
            }
        } finally {
            $zip.Dispose()
        }
        Move-Item -LiteralPath $temporaryPath -Destination $archivePath -Force
    } finally {
        if (Test-Path -LiteralPath $temporaryPath -PathType Leaf) {
            Remove-Item -LiteralPath $temporaryPath -Force
        }
    }
    $archivePath
}

try {
    $env:PATH = (Join-Path $qt 'bin') + ';' + $env:PATH
    $flags = @()
    if ($webEngine) {
        $compilerEnvironment['VSLANG'] = $env:VSLANG
        $env:VSLANG = '1033'
        if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue) -or $env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
            $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
            $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            if (-not $vs) { throw 'MSVC x64 Build Tools were not found.' }
            $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
            $lines = & $env:ComSpec /d /c "call `"$vcvars`" >nul && set"
            if ($LASTEXITCODE) { throw 'Unable to initialize the MSVC x64 compiler.' }
            foreach ($line in $lines) {
                if ($line -match '^(PATH|INCLUDE|LIB|LIBPATH|VCToolsInstallDir|VCINSTALLDIR|WindowsSdkDir|WindowsSDKVersion|UniversalCRTSdkDir|UCRTVersion|VSCMD_ARG_TGT_ARCH|VCToolsRedistDir)=(.*)$') {
                    $name = $Matches[1]
                    $compilerEnvironment[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
                    [Environment]::SetEnvironmentVariable($name, $Matches[2], 'Process')
                }
            }
        }
        $media = if (Test-Path -LiteralPath (Join-Path $qt 'lib\cmake\Qt6MultimediaWidgets')) { 'ON' } else { 'OFF' }
        $pdf = if (Test-Path -LiteralPath (Join-Path $qt 'lib\cmake\Qt6PdfWidgets')) { 'ON' } else { 'OFF' }
        $flags += '-DCHANDA_WEB_BROWSER=ON', "-DCHANDA_MEDIA_PLAYER=$media", "-DCHANDA_PDF_VIEWER=$pdf", '-DCMAKE_C_COMPILER=cl.exe', '-DCMAKE_CXX_COMPILER=cl.exe'
    } elseif (Test-Path -LiteralPath (Join-Path $compiler 'g++.exe')) {
        $env:PATH = $compiler + ';' + $env:PATH
        $flags += '-DCHANDA_WEB_BROWSER=OFF', '-DCHANDA_MEDIA_PLAYER=OFF', '-DCHANDA_PDF_VIEWER=OFF', "-DCMAKE_C_COMPILER=$compiler/gcc.exe", "-DCMAKE_CXX_COMPILER=$compiler/g++.exe"
    }
    $tests = if ($Test) { 'ON' } else { 'OFF' }
    cmake -S $PSScriptRoot -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt" "-DLISTVA_TESTS=$tests" @flags
    if ($LASTEXITCODE) { throw 'CMake configuration failed.' }
    if ($publishCommit -and (Select-String -LiteralPath (Join-Path $build 'CMakeCache.txt') -Pattern '^CHANDA_IMAP_HOST:[^=]+=.+')) {
        throw 'Public builds must not include a custom IMAP host. Use -LocalOnly for corporate builds.'
    }
    cmake --build $build --parallel
    if ($LASTEXITCODE) { throw 'Build failed.' }
    if ($Test) {
        $env:QT_PLUGIN_PATH = Join-Path $qt 'plugins'
        ctest --test-dir $build --output-on-failure
        if ($LASTEXITCODE) { throw 'Tests failed.' }
    }
    if ($PSBoundParameters.ContainsKey('OutputDirectory')) {
        $dist = [IO.Path]::GetFullPath($OutputDirectory)
        $stage = Join-Path $build 'windows-package'
    } else {
        # Install beside earlier builds so Windows can keep their executables open.
        $release = [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmssfff')
        $dist = Join-Path (Join-Path $PSScriptRoot 'dist\releases') $release
        $stage = $dist
    }
    cmake --install $build --prefix $stage
    if ($LASTEXITCODE) { throw 'Deployment failed.' }
    if ($stage -ne $dist) {
        foreach ($file in Get-ChildItem -LiteralPath $stage -File -Recurse) {
            $target = Join-Path $dist $file.FullName.Substring($stage.Length + 1)
            if ((Test-Path -LiteralPath $target -PathType Leaf) -and
                (Get-FileHash -LiteralPath $file.FullName).Hash -eq (Get-FileHash -LiteralPath $target).Hash) {
                continue
            }
            [void][IO.Directory]::CreateDirectory((Split-Path -Parent $target))
            Copy-Item -LiteralPath $file.FullName -Destination $target -Force
        }
    }
    $app = Join-Path $dist 'bin\Chanda.exe'
    if (-not (Test-Path -LiteralPath $app -PathType Leaf)) { throw "Missing application: $app" }
    if ($Portable) {
        $portablePath = New-PortableArchive -InstallDirectory $stage
        Write-Output $portablePath
        if ($Test) {
            # Check the shipped ZIP with the same validator used by Settings.
            $previousArchive = $env:CHANDA_CHECK_UPDATE_ARCHIVE
            try {
                $env:CHANDA_CHECK_UPDATE_ARCHIVE = $portablePath
                $check = Start-Process -FilePath (Join-Path $build 'listva_check.exe') -WorkingDirectory $build `
                    -ArgumentList '-platform offscreen -o portable-check.txt,txt portableUpdateArchive' `
                    -WindowStyle Hidden -Wait -PassThru
                Get-Content -LiteralPath (Join-Path $build 'portable-check.txt') -Encoding UTF8
                if ($check.ExitCode -ne 0) { throw 'The packaged update failed validation.' }
            } finally {
                $env:CHANDA_CHECK_UPDATE_ARCHIVE = $previousArchive
            }
        }
    }
    $shell = New-Object -ComObject WScript.Shell
    foreach ($directory in @($PSScriptRoot, $desktop) | Select-Object -Unique) {
        $shortcut = $shell.CreateShortcut((Join-Path $directory 'Chanda.lnk'))
        $shortcut.TargetPath = $app
        $shortcut.WorkingDirectory = $PSScriptRoot
        $shortcut.IconLocation = "$app,0"
        $shortcut.Description = 'Open Chanda'
        $shortcut.Save()
    }
    Write-Output $app
    if ($publishCommit) {
        $version = (Select-String -LiteralPath (Join-Path $build 'CMakeCache.txt') -Pattern '^CMAKE_PROJECT_VERSION:STATIC=(\S+)$').Matches[0].Groups[1].Value
        python (Join-Path $PSScriptRoot 'windows/publish_release.py') "v$version" $publishCommit $portablePath
        if ($LASTEXITCODE) { throw 'GitHub release publication failed. Rerun the build to retry.' }
    }
} finally {
    foreach ($name in $compilerEnvironment.Keys) {
        [Environment]::SetEnvironmentVariable($name, $compilerEnvironment[$name], 'Process')
    }
    $env:PATH = $oldPath
    $env:QT_PLUGIN_PATH = $oldPlugins
}
