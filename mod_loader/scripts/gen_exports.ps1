# Builds the /EXPORT linker argument list that maps the public export names onto
# the pfx_ prefixed implementations in src/version_proxy.c.
#
# ASCII only: Windows PowerShell 5.1 reads non-BOM files as ANSI and mangles UTF-8.

param(
    [Parameter(Mandatory = $true)]
    [string]$OutFile
)

$ErrorActionPreference = 'Stop'

# Order matches the system version.dll export ordinals (@1 .. @17)
$names = @(
    'GetFileVersionInfoA'
    'GetFileVersionInfoByHandle'
    'GetFileVersionInfoExA'
    'GetFileVersionInfoExW'
    'GetFileVersionInfoSizeA'
    'GetFileVersionInfoSizeExA'
    'GetFileVersionInfoSizeExW'
    'GetFileVersionInfoSizeW'
    'GetFileVersionInfoW'
    'VerFindFileA'
    'VerFindFileW'
    'VerInstallFileA'
    'VerInstallFileW'
    'VerLanguageNameA'
    'VerLanguageNameW'
    'VerQueryValueA'
    'VerQueryValueW'
)

$parts = New-Object System.Collections.Generic.List[string]
$i = 1
foreach ($n in $names) {
    $parts.Add(('/EXPORT:{0}=pfx_{0},@{1}' -f $n, $i))
    $i++
}

$argline = ($parts -join ' ')
$enc = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($OutFile, $argline, $enc)

Write-Host ("  exports = {0}" -f $names.Count)
