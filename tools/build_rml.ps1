# Invoked after Import-X86Toolchain. Only the Core sources are vendored.
# The bracelet supplies its own font engine and D3D9 render interface.
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath (Join-Path $PSScriptRoot '..')
try {
    $out = 'build\rmlui'
    $library = 'build\rmlui.lib'
    $vendor = 'vendor\RmlUi'
    $files = @(Get-ChildItem -LiteralPath $vendor -File -Recurse | Sort-Object FullName)
    $sources = @($files | Where-Object Extension -eq '.cpp')
    if (!$sources.Count) { throw "Missing RmlUi Core sources in $vendor" }

    # Rebuild as a unit for changes to any header, source, toolchain or this
    # recipe. Also account for removed files so stale objects never get linked.
    $stamp = "$out\inputs.txt"
    $inputs = @((Get-Item -LiteralPath $PSCommandPath), (Get-Item (Get-Command cl.exe).Source)) + $files
    $signature = ($inputs | ForEach-Object {
        "$($_.FullName) $($_.Length) $($_.LastWriteTimeUtc.Ticks)"
    }) -join "`n"
    if ((Test-Path -LiteralPath $library) -and (Test-Path -LiteralPath $stamp) -and
        (Get-Content -LiteralPath $stamp -Raw -Encoding UTF8) -ceq $signature) { return }

    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $pch = "$vendor\Source\Core\precompiled.h"
    $flags = @('/nologo', '/c', '/O2', '/MT', '/EHsc', '/std:c++17', '/utf-8', '/DNDEBUG',
               '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', '/DRMLUI_STATIC_LIB',
               '/I.', "/I$vendor\Include", "/FI$pch", "/Fp$out\core.pch")
    # Relative paths in response files work in non-ASCII project directories.
    $paths = @($sources | ForEach-Object { $_.FullName.Substring($PWD.Path.Length + 1) })
    $objects = @($sources | ForEach-Object { "$out\$($_.BaseName).obj" })
    $paths | Set-Content -LiteralPath "$out\sources.rsp" -Encoding Ascii
    $objects | Set-Content -LiteralPath "$out\objects.rsp" -Encoding Ascii
    '/DRMLUI_VERSION=\"6.3\"' | Set-Content -LiteralPath "$out\version.rsp" -Encoding Ascii
    Write-Host "Building RmlUi Core 6.3 (x86, $($sources.Count) sources)"
    '// /FI supplies the RmlUi precompiled header.' | Set-Content "$out\pch.cpp" -Encoding Ascii
    & cl.exe @flags "@$out\version.rsp" "/Yc$pch" "/Fo$out\pch.obj" "$out\pch.cpp"
    if ($LASTEXITCODE) { throw 'RmlUi precompiled header failed' }
    & cl.exe @flags "@$out\version.rsp" "/Yu$pch" "/Fo$out\" /MP6 "@$out\sources.rsp"
    if ($LASTEXITCODE) { throw 'RmlUi Core compilation failed' }
    & lib.exe /nologo /MACHINE:X86 "/OUT:$out\core.lib" "$out\pch.obj" "@$out\objects.rsp"
    if ($LASTEXITCODE) { throw 'RmlUi Core library creation failed' }
    Copy-Item -LiteralPath "$out\core.lib" -Destination $library -Force
    Set-Content -LiteralPath $stamp -Value $signature -NoNewline -Encoding UTF8
} finally {
    Pop-Location
}
