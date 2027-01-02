param(
    [switch]$Test,
    [switch]$SkipGpu,
    [string]$GameDir,
    [switch]$Fixtures,
    [switch]$Compare130,
    [switch]$UpdateLab,
    [switch]$ReleasePackage
)

$ErrorActionPreference = 'Stop'
if ($ReleasePackage) { $Test = $true }

function Invoke-BuildStep {
    param([string]$Tool, [string[]]$Arguments = @())
    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Tool failed with exit code $LASTEXITCODE"
    }
}

function Import-X86Toolchain {
    $finder = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $finder)) {
        throw 'Install Visual Studio with the x86 C++ toolchain and Windows SDK.'
    }
    # Use a file so toolchain discovery also works where redirected process
    # pipes are unavailable. Only import the four build-related variables.
    $probe = 'build\vs-' + [guid]::NewGuid().ToString('N') + '.txt'
    try {
        $query = '"' + $finder + '" -utf8 -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > ' + $probe
        Invoke-BuildStep $env:ComSpec @('/d', '/c', $query)
        $install = Get-Content -LiteralPath $probe -Encoding UTF8 -Raw
        if (-not $install) { throw 'No Visual Studio x86 C++ tools found.' }
        $vcvars = Join-Path $install.Trim() 'VC\Auxiliary\Build\vcvarsall.bat'
        if (-not (Test-Path -LiteralPath $vcvars)) { throw "Missing $vcvars" }
        $query = '"' + $vcvars + '" x86 >nul && (set PATH& set INCLUDE& set LIB) > ' + $probe
        Invoke-BuildStep $env:ComSpec @('/d', '/u', '/c', $query)
        foreach ($line in (Get-Content -LiteralPath $probe -Encoding Unicode)) {
            if ($line -match '^(PATH|INCLUDE|LIB|LIBPATH)=(.*)$') {
                [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
            }
        }
    } finally {
        if (Test-Path -LiteralPath $probe) { Remove-Item -LiteralPath $probe }
    }
}

function Invoke-BraceletTest {
    param([string]$Name, [string[]]$Inputs = @())
    $exe = "build\tests\$Name.exe"
    # Declare asInvoker explicitly so Windows never mistakes a test named
    # "update" for a legacy elevated installer.
    Invoke-BuildStep link.exe (@('/NOLOGO', '/MACHINE:X86', '/MANIFEST:EMBED', "/OUT:$exe", "build\tests\$Name.obj") + $Inputs + $libs)
    if ($Name -ne 'preview' -or !$SkipGpu) { Invoke-BuildStep ".\$exe" }
}

if ($GameDir) { $GameDir = (Resolve-Path -LiteralPath $GameDir).ProviderPath }
$withFixtures = $Fixtures -or $GameDir
if ($Compare130 -and (!$withFixtures -or $SkipGpu)) {
    throw 'Use -Compare130 with -Fixtures and an available D3D9 device.'
}
$oldEnv = @{}
foreach ($name in 'PATH', 'INCLUDE', 'LIB', 'LIBPATH') {
    $oldEnv[$name] = [Environment]::GetEnvironmentVariable($name)
}
Push-Location -LiteralPath $PSScriptRoot
try {
    New-Item -ItemType Directory -Force -Path 'build', 'dist' | Out-Null
    if (!(Test-Path -LiteralPath 'sdk\l4n_plugin.h' -PathType Leaf)) {
        if (!$GameDir -or !(Test-Path -LiteralPath "$GameDir\bin\neko\plugins\l4n_plugin.h" -PathType Leaf)) {
            throw 'Supply sdk\l4n_plugin.h (L4N plugin API v2) or pass -GameDir with L4N installed.'
        }
        Copy-Item -LiteralPath "$GameDir\bin\neko\plugins\l4n_plugin.h" -Destination 'sdk\l4n_plugin.h'
    }
    if (!(Test-Path -LiteralPath 'tools\inventory.png' -PathType Leaf)) {
        if (!$GameDir) { throw 'Pass -GameDir once to generate the inventory cache from the game VPK.' }
        Invoke-BuildStep python.exe @('-B','tools\inventory.py','--game-dir',$GameDir)
    }
    Invoke-BuildStep python.exe @('-B', 'tools\assets.py')
    Import-X86Toolchain
    & .\tools\build_rml.ps1
    Invoke-BuildStep fxc.exe @('/nologo', '/O3', '/T', 'vs_3_0', '/E', 'VS',
                               '/Fh', 'build\wrist_vs.inc', '/Vn', 'wristVS', 'src\wrist.hlsl')
    Invoke-BuildStep fxc.exe @('/nologo', '/O3', '/T', 'ps_3_0', '/E', 'PS',
                               '/Fh', 'build\wrist_ps.inc', '/Vn', 'wristPS', 'src\wrist.hlsl')
    foreach ($entry in 'TrackVS','MaskPS','MotionPS') {
        $profile = if ($entry -eq 'TrackVS') { 'vs_3_0' } else { 'ps_3_0' }
        Invoke-BuildStep fxc.exe @('/nologo', '/O3', '/T', $profile, '/E', $entry,
                                   '/Fh', "build\$entry.inc", '/Vn', "output$entry", 'src\outputs.hlsl')
    }
    Invoke-BuildStep rc.exe @('/nologo', '/fo', 'build\assets.res', 'build\assets.rc')

    $flags = @('/nologo', '/O2', '/MT', '/EHsc', '/std:c++17', '/W4', '/utf-8',
               '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', '/I.', '/Isrc', '/Ibuild', '/c', '/MP4')
    $libs = @('user32.lib', 'd3d9.lib')
    # Embed the document verbatim. Bake the same layouts for the fallback
    # renderer and check their geometry before compiling the main plugin.
    $rml = Get-Content -LiteralPath 'src\bracelet.rml' -Raw -Encoding UTF8
    if (!$rml -or $rml.Contains(')HUD"')) { throw 'Invalid embedded bracelet.rml document.' }
    Set-Content -LiteralPath 'build\bracelet.inc' -Encoding UTF8 -NoNewline -Value ('R"HUD(' + $rml + ')HUD"')
    $layout = @('build\layout.obj', 'build\rmlui.lib')
    Invoke-BuildStep cl.exe ($flags + @('/Ivendor\RmlUi\Include', '/DRMLUI_STATIC_LIB', '/DNDEBUG',
                                       '/Fobuild\', 'src\layout.cpp', 'tools\bake_layout.cpp'))
    Invoke-BuildStep link.exe (@('/NOLOGO', '/MACHINE:X86', '/OUT:build\bake_layout.exe',
                                 'build\bake_layout.obj', 'user32.lib') + $layout)
    Invoke-BuildStep '.\build\bake_layout.exe'

    $sources = @(Get-ChildItem -LiteralPath 'src' -Filter '*.cpp' -File |
                 Where-Object Name -ne 'layout.cpp' | Sort-Object Name)
    $files = @($sources | ForEach-Object { 'src\' + $_.Name })
    $objects = @($sources | ForEach-Object { 'build\' + $_.BaseName + '.obj' })
    Invoke-BuildStep cl.exe ($flags + @('/Fobuild\') + $files)
    $dllName = 'IntelligentBracelet.dll'
    $stagedDll = Join-Path 'build' $dllName
    # Linking over a previous .DLL can leave the original directory entry in place.
    foreach ($file in (Get-ChildItem -LiteralPath 'build' -File -Force)) {
        if ($file.Name -ieq $dllName -and $file.Name -cne $dllName) {
            Remove-Item -LiteralPath $file.FullName
        }
    }
    Invoke-BuildStep link.exe (@('/NOLOGO', '/DLL', '/MACHINE:X86', '/OPT:REF', '/OPT:ICF',
        "/OUT:$stagedDll", '/IMPLIB:build\IntelligentBracelet.lib', 'build\assets.res') + $objects + $layout + $libs)

    if ($GameDir) {
        # Read the installed VPKs before testing pose. Fixtures never go in dist.
        Invoke-BuildStep python.exe @('-B', 'tools\arm_fixture.py', $GameDir, 'build\fixtures')
    }
    if ($Test -or $UpdateLab -or $withFixtures) {
        New-Item -ItemType Directory -Force -Path 'build\tests' | Out-Null
        $testFiles = @()
        if ($Test -or $UpdateLab) { $testFiles += 'tests\update.cpp','tests\update_package.cpp' }
        if ($ReleasePackage) { $testFiles += 'tests\release.cpp' }
        if ($Test) { $testFiles += 'tests\menu.cpp', 'tests\player.cpp', 'tests\portraits.cpp', 'tests\pose.cpp', 'tests\motion.cpp', 'tests\tips.cpp', 'tests\smoke.cpp', 'tests\integration.cpp' }
        if ($withFixtures) { $testFiles += 'tests\preview.cpp', 'tests\paint.cpp' }
        # Keep tests/player.obj and tests/pose.obj distinct from their production counterparts.
        Invoke-BuildStep cl.exe ($flags + @('/Fobuild\tests\') + $testFiles)
    }
    if ($Test -or $UpdateLab) {
        # The test trust anchor and synthetic builds exist only in build/.
        $lab = 'build\update-tests'
        Invoke-BuildStep python.exe @('-B','tools\update_package.py','key')
        Invoke-BuildStep python.exe @('-B','tools\update_package.py','fixtures','--dll',$stagedDll)
        Invoke-BuildStep cl.exe ($flags + @('/DIB_UPDATE_PACKAGE_TEST','/Fobuild\tests\package_impl.obj','src\update_package.cpp'))
        Invoke-BraceletTest update_package @('build\tests\package_impl.obj')
        $labUnits = @('plugin','settings','update','update_package')
        $common = @($sources | Where-Object { $_.BaseName -notin $labUnits } | ForEach-Object { 'build\' + $_.BaseName + '.obj' })
        foreach ($revision in 'old','next') {
            $dir = "$lab\$revision"
            New-Item -ItemType Directory -Force -Path $dir | Out-Null
            $defs = @('/DIB_UPDATE_LAB')
            $res = 'build\assets.res'
            if ($revision -eq 'next') {
                $defs += '/DIB_LAB_NEXT'
                $res = "$dir\assets.res"
                Invoke-BuildStep rc.exe @('/nologo','/d','IB_LAB_NEXT','/fo',$res,'build\assets.rc')
            }
            Invoke-BuildStep cl.exe ($flags + $defs + @("/Fo$dir\") + @($labUnits | ForEach-Object { "src\$_.cpp" }))
            Invoke-BuildStep link.exe (@('/NOLOGO','/DLL','/MACHINE:X86','/OPT:REF','/OPT:ICF',
                "/OUT:$dir\$dllName","/IMPLIB:$dir\IntelligentBracelet.lib",$res) +
                @($labUnits | ForEach-Object { "$dir\$_.obj" }) + $common + $layout + $libs)
        }
        Invoke-BuildStep python.exe @('-B','tools\update_package.py','pack','--dll',"$lab\next\$dllName",
            '--version','1.5.3','--build','1503003','--out',"$lab\next.zip")
        Invoke-BraceletTest update
    }
    if ($Test) {
        Invoke-BraceletTest menu @('build\settings.obj')
        Invoke-BraceletTest player @('build\player.obj')
        Invoke-BraceletTest portraits @('build\portraits.obj')
        Invoke-BraceletTest pose @('build\pose.obj')
        Invoke-BraceletTest motion
        Invoke-BraceletTest tips
        Invoke-BraceletTest smoke
        Invoke-BraceletTest integration
        if ($withFixtures -and !$SkipGpu) { Invoke-BuildStep '.\build\tests\integration.exe' @('-gpu') }
    }
    if ($withFixtures) {
        Invoke-BraceletTest preview (@('build\tests\paint.obj', 'build\pose.obj', 'build\render.obj', 'build\portraits.obj', 'build\outputs.obj', 'build\assets.res') + $layout)
        # Leave the quality atlas out of this executable only. The automatic
        # fallback must match an explicit compatibility draw pixel for pixel.
        Set-Content -LiteralPath 'build\fallback.rc' -Encoding Ascii -Value @('101 RCDATA "build\\atlas.bin"', '103 RCDATA "build\\portraits.bin"')
        Invoke-BuildStep rc.exe @('/nologo', '/fo', 'build\fallback.res', 'build\fallback.rc')
        Invoke-BuildStep link.exe (@('/NOLOGO', '/MACHINE:X86', '/OUT:build\tests\fallback.exe',
            'build\tests\preview.obj', 'build\tests\paint.obj', 'build\pose.obj', 'build\render.obj', 'build\portraits.obj', 'build\outputs.obj',
            'build\fallback.res') + $layout + $libs)
        if (!$SkipGpu) { Invoke-BuildStep '.\build\tests\fallback.exe' @('-fallback') }
        if ($Compare130) { Invoke-BuildStep python.exe @('-B', 'tools\compare_render.py') }
    }

    # Publish only after all requested checks pass. A bad version resource
    # must never redirect a dev build into the maintenance / previous folder.
    $version = (Get-Item -LiteralPath $stagedDll).VersionInfo.ProductVersion
    if ($version -cne '1.5.3') { throw "Unexpected build version: $version" }
    if ($ReleasePackage) {
        $signedZip = 'build\release\IntelligentBracelet.zip'
        Invoke-BuildStep link.exe (@('/NOLOGO','/MACHINE:X86','/MANIFEST:EMBED',
            '/OUT:build\tests\release.exe','build\tests\release.obj','build\update_package.obj') + $libs)
        Invoke-BuildStep python.exe @('-B','tools\update_package.py','release')
        Invoke-BuildStep '.\build\tests\release.exe' @($signedZip, $stagedDll)
    }
    $publishDir = Join-Path 'dist' $version
    # A local rebuild must not separate a signed package from its matching DLL.
    if (!$ReleasePackage -and (Test-Path -LiteralPath "$publishDir\IntelligentBracelet.vpk")) {
        $publishDir = Join-Path 'dist' "$version-local"
    }
    $dll = Join-Path $publishDir $dllName
    New-Item -ItemType Directory -Force -Path $publishDir, "$publishDir\sdk", "$publishDir\licenses" | Out-Null
    Copy-Item -LiteralPath 'tools\AddBraceletKey.ps1' -Destination $publishDir -Force
    Copy-Item -LiteralPath 'LICENSE' -Destination $publishDir -Force
    foreach ($doc in 'README.md','VALIDATION.md','CHANGELOG.md') {
        $content = Get-Content -LiteralPath $doc -Raw -Encoding UTF8
        $content = $content.Replace('](vendor/RmlUi/LICENSE.txt)', '](licenses/RmlUi.txt)')
        $content = $content.Replace('](vendor/RmlUi/Include/RmlUi/Core/Containers/LICENSE.txt)', '](licenses/RmlUi-Containers.txt)')
        Set-Content -LiteralPath (Join-Path $publishDir $doc) -Encoding UTF8 -NoNewline -Value $content
    }
    Copy-Item -LiteralPath 'sdk\ib_outputs.h','sdk\OUTPUTS.md' -Destination "$publishDir\sdk" -Force
    Copy-Item -LiteralPath 'vendor\RmlUi\LICENSE.txt' -Destination "$publishDir\licenses\RmlUi.txt" -Force
    Copy-Item -LiteralPath 'vendor\RmlUi\Include\RmlUi\Core\Containers\LICENSE.txt' -Destination "$publishDir\licenses\RmlUi-Containers.txt" -Force
    Copy-Item -LiteralPath $stagedDll -Destination $dll -Force
    $published = @(Get-ChildItem -LiteralPath $publishDir -File -Force | Where-Object Name -ieq 'IntelligentBracelet.dll')
    if ($published.Count -ne 1 -or $published[0].Name -cne $dllName) {
        throw "Expected exactly one plugin named $dll with this exact casing."
    }
    Write-Host "Built $dll"
    if ($ReleasePackage) {
        $package = Join-Path $publishDir 'IntelligentBracelet.vpk'
        Copy-Item -LiteralPath $signedZip -Destination $package -Force
        Write-Host "Signed $package (ZIP with signed comment)"
    }
} finally {
    foreach ($name in $oldEnv.Keys) {
        [Environment]::SetEnvironmentVariable($name, $oldEnv[$name], 'Process')
    }
    Pop-Location
}
