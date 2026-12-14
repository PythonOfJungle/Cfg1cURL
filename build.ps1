#requires -Version 7.2
[CmdletBinding()]
param(
    [string]$Iscc,
    [string]$Toolchain = "$env:ProgramFiles\llvm-mingw-20261202-ucrt-x86_64",
    [switch]$TestsOnly,
    [switch]$NoInstaller,
    [switch]$Incremental
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Push-Location -LiteralPath $PSScriptRoot
try {
    $bin = Join-Path $Toolchain 'bin'
    $compiler = Join-Path $bin 'clang++.exe'
    if (!(Test-Path -LiteralPath $compiler -PathType Leaf)) { throw 'Specify -Toolchain with the LLVM-MinGW root directory (see README).' }
    $versionText = Get-Content -LiteralPath native/version.h -Raw
    if ($versionText -notmatch 'CFG_VERSION_STRING L"(\d+\.\d+\.\d+)"') { throw 'Version missing in native/version.h' }
    $version = $Matches[1]
    $obj = 'native/obj'
    New-Item -ItemType Directory -Force "$obj/deps", 'dist' | Out-Null
    $deps = @(
        @('json.hpp', 'nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp', 'AAF127C04CB31C406E5B04A63F1AE89369FCCDE6D8FA7CDDA1ED4F32DFC5DE63'),
        @('json.LICENSE', 'nlohmann/json/v3.12.0/LICENSE.MIT', '46A65CFFD1EA955132D95A8DD921640714A8D6B537D2E4E482D31145AE95B603'),
        @('toml.hpp', 'marzer/tomlplusplus/v3.4.0/toml.hpp', '6B5172AD4DD6519AEC67B919181FA7A38A2234131E5B2AFA232DFE444819783E'),
        @('toml.LICENSE', 'marzer/tomlplusplus/v3.4.0/LICENSE', '529BC3900A9571E49DB285B0DF432397E70B881CC3BF48DE6667AE74FF4B06D8')
    )
    foreach ($dep in $deps) {
        $path = "$obj/deps/$($dep[0])"
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) {
            Invoke-WebRequest "https://raw.githubusercontent.com/$($dep[1])" -OutFile $path -MaximumRetryCount 2
        }
        if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $dep[2]) { throw "Dependency checksum mismatch: $path" }
    }
    # toml++ 3.4.0 groups TOML 1.1 with three unadopted extensions. Disable just
    # those lexer branches, including repeated/dotted keys omitted by the AST.
    $toml = [IO.File]::ReadAllText("$PSScriptRoot/$obj/deps/toml.hpp")
    $strict = $toml -replace '(?m)^#if TOML_LANG_UNRELEASED (?=// toml/(issues/644|pull/891|issues/562) )','#if 0 '
    $header = "$PSScriptRoot/$obj/deps/toml_cfg.hpp"
    if (![IO.File]::Exists($header) -or [IO.File]::ReadAllText($header) -cne $strict) {
        [IO.File]::WriteAllText($header, $strict)
    }
    $notices = foreach ($library in 'json','toml') {
        "$library.hpp"
        [IO.File]::ReadAllText("$PSScriptRoot/$obj/deps/$library.LICENSE").TrimEnd()
        ''
    }
    $notices -join "`n" | Set-Content -LiteralPath "$obj/THIRD-PARTY.txt" -Encoding utf8NoBOM
    & "$bin\windres.exe" -I native -c 65001 -i native/app.rc -o "$obj/app.o"
    if ($LASTEXITCODE) { throw 'Resource compilation failed.' }

    $flags = @('-std=c++20','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00','-DNDEBUG','-Inative',
        '-Itests/native','-isystem','native/obj/deps','-Os','-ffunction-sections','-fdata-sections',
        '-Wall','-Wextra','-Wpedantic','-Werror=return-type',"-ffile-prefix-map=$PSScriptRoot=.")
    $headers = Get-ChildItem native,tests/native,"$obj/deps" -File | Where-Object Extension -in '.h','.hpp'
    $inputs = @($headers) + @(Get-Item -LiteralPath $PSCommandPath, $compiler)
    $latest = ($inputs | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1).LastWriteTimeUtc
    $sources = Get-ChildItem -Path 'native/*.cpp','tests/native/*.cpp' -File
    $objects = @("$obj/app.o")
    $testObjects = @()
    $jobs = foreach ($file in $sources) {
        $source = [IO.Path]::GetRelativePath($PSScriptRoot, $file.FullName)
        $object = "$obj/$($source.Replace('\','-').Replace('/','-')).o"
        if ($source.StartsWith('tests')) { $testObjects += $object }
        elseif ($file.Name -eq 'main.cpp') { $main = $object }
        else { $objects += $object }
        $old = Get-Item -LiteralPath $object -ErrorAction SilentlyContinue
        if (!$Incremental -or !$old -or $old.LastWriteTimeUtc -lt $latest -or $old.LastWriteTimeUtc -lt $file.LastWriteTimeUtc) {
            [PSCustomObject]@{ Source=$source; Object=$object }
        }
    }
    $errorsFound = $jobs | ForEach-Object -ThrottleLimit 6 -Parallel {
        if (!$_) { return }
        $switches = $using:flags
        & $using:compiler @switches -c $_.Source -o $_.Object
        if ($LASTEXITCODE) { $_.Source }
    }
    if ($errorsFound) { throw "Compilation failed: $errorsFound" }
    $link = @('-static','-s','-Wl,--gc-sections,--no-insert-timestamp','-Wl,--nxcompat,--dynamicbase,--high-entropy-va',
        '-lwinhttp','-lws2_32','-liphlpapi','-lwtsapi32','-lwbemuuid','-loleaut32','-lole32',
        '-ladvapi32','-lshell32','-lcrypt32','-lbcrypt','-luuid','-lxmllite','-lshlwapi','-lnormaliz',
        '-luxtheme','-lcomctl32','-lcomdlg32','-lgdi32','-luser32','-lversion')
    & $compiler -o "$obj/tests.exe" -municode @objects @testObjects @link
    if ($LASTEXITCODE) { throw 'Test linking failed.' }
    & "$obj/tests.exe"
    if ($LASTEXITCODE) { throw "Tests failed (exit $LASTEXITCODE)." }
    if ($TestsOnly) { return }

    & $compiler -o "$obj/Cfg1cURL.exe" -municode -mwindows @objects $main @link
    if ($LASTEXITCODE) { throw 'Linking failed.' }
    $image = & "$bin\llvm-objdump.exe" -p "$obj/Cfg1cURL.exe"
    $imports = $image | Select-String 'DLL Name:'
    if ($image -match '\b(GetDpiForWindow|AdjustWindowRectExForDpi|SystemParametersInfoForDpi)\s*$') {
        throw 'DPI functions introduced in Windows 10 1607 must be resolved at runtime.'
    }
    if ($LASTEXITCODE -or !$imports -or ($imports -match 'libc\+\+|libunwind|libgcc|libwinpthread|mscoree|coreclr')) {
        throw "Unexpected runtime dependencies: $imports"
    }
    $exe = Join-Path $PSScriptRoot "$obj/Cfg1cURL.exe"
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
                '--licenses' { if ($result -cne [IO.File]::ReadAllText((Join-Path $PSScriptRoot "$obj/THIRD-PARTY.txt"))) { throw 'License mismatch.' } }
                default {
                    foreach ($required in '--manual', 'cfg1c://', '--register-codex', '--bind', '--resolve', '--codex-project') {
                        if (-not $result.Contains($required)) { throw "Missing help for $required." }
                    }
                }
            }
        }
        finally { $process.Dispose() }
    }

    Copy-Item -LiteralPath $exe,"$obj/THIRD-PARTY.txt" -Destination 'dist' -Force
    $exe = Join-Path $PSScriptRoot 'dist\Cfg1cURL.exe'
    if ($NoInstaller) { return }
    if (-not $Iscc) {
        $Iscc = @(
            (Get-Command ISCC.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source)
            (Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Inno Setup 6\ISCC.exe')
            (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe')
        ) | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } | Select-Object -First 1
    }
    if (-not $Iscc) { throw 'Inno Setup 6 not found. Specify -Iscc with the path to ISCC.exe.' }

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
