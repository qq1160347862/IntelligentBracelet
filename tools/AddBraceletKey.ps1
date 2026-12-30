[CmdletBinding(SupportsShouldProcess)]
param([Parameter(Mandatory)][string]$GameDir)

# Optional, run manually while the game is closed. Add a visible action to
# the keyboard menu only. Never write config.cfg, issue bind, or change INIs.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $GameDir).ProviderPath
$path = Join-Path $root 'left4dead2\scripts\kb_act.lst'
if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
    throw 'Expected an existing left4dead2\scripts\kb_act.lst under -GameDir.'
}
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$original = [IO.File]::ReadAllBytes($path)
$text = $utf8.GetString($original)
if ($text.Contains([char]0) -or $text -notmatch '(?im)^[\t \uFEFF]*"?blank"?[\t ]+') {
    throw 'Unrecognized keyboard action file. No changes made.'
}
if ($text -match '(?im)^[\t \uFEFF]*"?ib_team_toggle"?[\t ]+') {
    Write-Output 'IntelligentBracelet key action already present.'
    return
}
if (-not $PSCmdlet.ShouldProcess($path, 'Back up and add IntelligentBracelet key action')) { return }
$nl = if ($text.Contains("`r`n")) { "`r`n" } else { "`n" }
$action = '"ib_team_toggle"    "切换队友界面（检视时）"'
$header = [regex]::Match($text, '(?im)^[\t \uFEFF]*"?blank"?[\t ]+"?IntelligentBracelet"?[\t ]*(?=\r?$)')
if ($header.Success) {
    $text = $text.Insert($header.Index + $header.Length, $nl + $action)
} else {
    if (-not $text.EndsWith("`n")) { $text += $nl }
    $text += '"blank"    "=========================="' + $nl
    $text += '"blank"    "IntelligentBracelet"' + $nl
    $text += $action + $nl
}
$suffix = [guid]::NewGuid().ToString('N')
$temp = "$path.$suffix.tmp"
$backup = "$path.IntelligentBracelet.$suffix.bak"
try {
    [IO.File]::WriteAllBytes($temp, $utf8.GetBytes($text))
    if (-not [Linq.Enumerable]::SequenceEqual($original, [IO.File]::ReadAllBytes($path))) {
        throw 'Keyboard action file changed during this operation. No changes made.'
    }
    [IO.File]::Replace($temp, $path, $backup)
    Write-Output "Added IntelligentBracelet. Original saved to $backup"
} finally {
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp }
}
