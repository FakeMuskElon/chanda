param(
    [string] $QtRoot = (Join-Path $PSScriptRoot '.qt'),
    [switch] $Test,
    [string] $OutputDirectory = (Join-Path $PSScriptRoot 'dist')
)

$ErrorActionPreference = 'Stop'
$qt = (Resolve-Path -LiteralPath $QtRoot).Path
$compiler = Join-Path $qt 'Tools\mingw1310_64\bin'
$build = Join-Path $PSScriptRoot 'build\native'
$dist = [IO.Path]::GetFullPath($OutputDirectory)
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
    # Deploy into a staging folder so Qt can refresh files while the app is running.
    $stage = Join-Path (Split-Path -Parent $build) 'windows-package'
    cmake --install $build --prefix $stage
    if ($LASTEXITCODE) { throw 'Deployment failed.' }
    foreach ($file in Get-ChildItem -LiteralPath $stage -File -Recurse) {
        $target = Join-Path $dist $file.FullName.Substring($stage.Length + 1)
        if ((Test-Path -LiteralPath $target -PathType Leaf) -and
            (Get-FileHash -LiteralPath $file.FullName).Hash -eq (Get-FileHash -LiteralPath $target).Hash) {
            continue
        }
        [void][IO.Directory]::CreateDirectory((Split-Path -Parent $target))
        Copy-Item -LiteralPath $file.FullName -Destination $target -Force
    }
    $app = Join-Path $dist 'bin\Chanda.exe'
    $shell = New-Object -ComObject WScript.Shell
    $shortcut = $shell.CreateShortcut((Join-Path $PSScriptRoot 'Chanda.lnk'))
    $shortcut.TargetPath = $app
    $shortcut.WorkingDirectory = $PSScriptRoot
    $shortcut.IconLocation = "$app,0"
    $shortcut.Description = 'Open Chanda'
    $shortcut.Save()
    Write-Output $app
} finally {
    $env:PATH = $oldPath
    $env:QT_PLUGIN_PATH = $oldPlugins
}