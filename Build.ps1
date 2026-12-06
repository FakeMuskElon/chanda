param(
    [string] $QtRoot = (Join-Path $PSScriptRoot '.qt'),
    [switch] $Test,
    [string] $OutputDirectory
)

$ErrorActionPreference = 'Stop'
$qt = (Resolve-Path -LiteralPath $QtRoot).Path
$compiler = Join-Path $qt 'Tools\mingw1310_64\bin'
$build = Join-Path $PSScriptRoot 'build\native'
$desktop = [Environment]::GetFolderPath('DesktopDirectory')
if (-not $desktop) { throw 'Windows desktop directory was not found.' }
$oldPath = $env:PATH
$oldPlugins = $env:QT_PLUGIN_PATH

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
