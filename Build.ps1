[CmdletBinding()]
param([switch]$Test)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $fx = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319"
    $kits = "${env:ProgramFiles(x86)}\Windows Kits\10\UnionMetadata"
    $meta = Get-ChildItem "$kits\10.*\Windows.winmd" -ErrorAction SilentlyContinue |
        Sort-Object { [version]$_.Directory.Name } -Descending | Select-Object -First 1
    if (!$meta -or [version]$meta.Directory.Name -lt [version]'10.0.17763.0') {
        throw 'Install Windows SDK 10.0.17763.0 or later with Windows.winmd.'
    }
    if (!(Test-Path "$fx\csc.exe")) { throw 'The .NET Framework x64 compiler is required.' }
    $refs = @("/r:$($meta.FullName)")
    foreach ($dll in @('System.Runtime.WindowsRuntime','System.Runtime','System.Runtime.InteropServices.WindowsRuntime',
            'WPF\PresentationFramework','WPF\PresentationCore','WPF\WindowsBase','System.Xaml','System.Windows.Forms','System.Drawing')) {
        $refs += "/r:$fx\$dll.dll"
    }
    if (!(Test-Path .\src\Panel.ico)) { & .\src\Icon.ps1 }
    New-Item -ItemType Directory -Path build -Force | Out-Null
    $source = @(Get-ChildItem -LiteralPath src -Filter '*.cs' -File | Sort-Object Name | ForEach-Object { $_.FullName })
    $common = @('/nologo','/utf8output','/optimize+','/win32icon:src\Panel.ico','/resource:src\Panel.xaml,Panel.xaml')
    & "$fx\csc.exe" @common @refs /target:winexe /out:build\ShotPanel.exe @source
    if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
    if ($Test) {
        & "$fx\csc.exe" @common @refs /target:exe /out:build\Test.exe /main:Test @source tests\Test.cs
        if ($LASTEXITCODE -ne 0) { throw 'Test build failed' }
        & .\build\Test.exe
        if ($LASTEXITCODE -ne 0) { throw 'Tests failed' }
    }
} finally {
    Pop-Location
}
