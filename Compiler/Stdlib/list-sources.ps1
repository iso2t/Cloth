# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

param([string]$SourceRoot)

$ErrorActionPreference = 'Stop'
$root = (Get-Item -LiteralPath $SourceRoot).FullName
Get-ChildItem -LiteralPath $root -Recurse | Sort-Object FullName -Descending | ForEach-Object {
    $name = $_.FullName.Substring($root.Length + 1).Replace('\', '/')
    if ($_.PSIsContainer) {
        $name + '/'
    } elseif ($_.Extension -in '.co', '.clib') {
        $name
    }
}
