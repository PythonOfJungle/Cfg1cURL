#requires -Version 7.2
[CmdletBinding()]
param([string]$Iscc)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Push-Location -LiteralPath $PSScriptRoot
try {
    if (-not $Iscc) {
        $Iscc = @(
            (Get-Command ISCC.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source)
            (Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Inno Setup 6\ISCC.exe')
            (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe')
        ) | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } | Select-Object -First 1
    }
    if (-not $Iscc) { throw 'Inno Setup 6 not found. Specify -Iscc with the path to ISCC.exe.' }

    $project = 'src/Cfg1cURL/Cfg1cURL.csproj'
    $version = ([xml](Get-Content -Raw -LiteralPath $project)).Project.PropertyGroup.Version
    if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'Expected a three-part release version.' }
    dotnet run --project tests/Cfg1cURL.Tests -c Release
    if ($LASTEXITCODE) { throw 'Tests failed.' }
    dotnet publish $project -c Release -r win-x64 -p:PublishProfile=win-x64
    if ($LASTEXITCODE) { throw 'Publish failed.' }

    $exe = Join-Path $PSScriptRoot 'dist\Cfg1cURL.exe'
    $setup = Join-Path $PSScriptRoot 'dist\Cfg1cURL-Setup.exe'
    $manual = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'MANUAL.md'))
    foreach ($option in '--help', '-h', '/?', '--manual', '--version', '--licenses') {
        $info = [Diagnostics.ProcessStartInfo]::new($exe, $option)
        $info.UseShellExecute = $false
        $info.RedirectStandardOutput = $true
        $info.StandardOutputEncoding = [Text.Encoding]::UTF8
        $process = [Diagnostics.Process]::Start($info)
        try {
            $output = $process.StandardOutput.ReadToEndAsync()
            if (-not $process.WaitForExit(15000)) { $process.Kill(); throw "Timeout for $option" }
            $result = $output.GetAwaiter().GetResult()
            if ($process.ExitCode) { throw "Failed command $option" }
            switch ($option) {
                '--manual' { if ($result -cne $manual) { throw 'Embedded manual does not match MANUAL.md.' } }
                '--version' { if ($result.Trim() -cne "Cfg1cURL $version") { throw 'Version mismatch.' } }
                '--licenses' { if ($result -cne [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'Tomlyn.LICENSE.txt'))) { throw 'License mismatch.' } }
                default {
                    foreach ($required in '--manual', 'cfg1c://', '--register-codex', '--bind', '--resolve', '--codex-project') {
                        if (-not $result.Contains($required)) { throw "Missing help for $required." }
                    }
                }
            }
        }
        finally { $process.Dispose() }
    }

    & $Iscc /Qp "/DReleaseVersion=$version" 'installer\Cfg1cURL.iss'
    if ($LASTEXITCODE) { throw 'Installer compilation failed.' }
    $checksums = foreach ($path in $exe, $setup) {
        $file = Get-Item -LiteralPath $path
        if ($file.VersionInfo.FileVersionRaw -ne [version]"$version.0") { throw "Unexpected file version in $path" }
        # Inno Setup pads version strings with spaces.
        if ($file.VersionInfo.CompanyName.TrimEnd() -cne 'Python of Jungle') { throw "Unexpected publisher in $path" }
        $hash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $($file.Name)"
    }
    $checksums | Set-Content -LiteralPath 'dist\SHA256SUMS.txt' -Encoding ascii
    $checksums
}
finally { Pop-Location }
