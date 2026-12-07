param(
    [string] $QtRoot = (Join-Path $PSScriptRoot '.qt'),
    [switch] $Test,
    [string] $OutputDirectory,
    [switch] $Portable
)

$ErrorActionPreference = 'Stop'
$qt = (Resolve-Path -LiteralPath $QtRoot).Path
$compiler = Join-Path $qt 'Tools\mingw1310_64\bin'
$build = Join-Path $PSScriptRoot 'build\native'
$desktop = [Environment]::GetFolderPath('DesktopDirectory')
if (-not $desktop) { throw 'Windows desktop directory was not found.' }
$oldPath = $env:PATH
$oldPlugins = $env:QT_PLUGIN_PATH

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
    if (Test-Path -LiteralPath (Join-Path $compiler 'g++.exe')) {
        $env:PATH = $compiler + ';' + $env:PATH
        $flags += "-DCMAKE_C_COMPILER=$compiler/gcc.exe", "-DCMAKE_CXX_COMPILER=$compiler/g++.exe"
    }
    $tests = if ($Test) { 'ON' } else { 'OFF' }
    cmake -S $PSScriptRoot -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt" "-DLISTVA_TESTS=$tests" @flags
    if ($LASTEXITCODE) { throw 'CMake configuration failed.' }
    cmake --build $build --parallel
    if ($LASTEXITCODE) { throw 'Build failed.' }
    if ($Test) {
        $env:QT_PLUGIN_PATH = Join-Path $qt 'plugins'
        ctest --test-dir $build --output-on-failure
        if ($LASTEXITCODE) { throw 'Tests failed.' }
    }
    if ($PSBoundParameters.ContainsKey('OutputDirectory')) {
        $dist = [IO.Path]::GetFullPath($OutputDirectory)
        $stage = Join-Path (Split-Path -Parent $build) 'windows-package'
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
        New-PortableArchive -InstallDirectory $stage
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
} finally {
    $env:PATH = $oldPath
    $env:QT_PLUGIN_PATH = $oldPlugins
}
