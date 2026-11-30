# Read normal PE imports without requiring dumpbin or loading vendor DLLs.
function Get-PeImportedDlls {
    param([Parameter(Mandatory = $true)][string]$Path)

    $bytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Path).Path)
    if ($bytes.Length -lt 64 -or [BitConverter]::ToUInt16($bytes, 0) -ne 0x5A4D) {
        throw "Not a PE executable: $Path"
    }
    $pe = [BitConverter]::ToInt32($bytes, 0x3C)
    if ($pe -lt 0 -or $pe + 24 -gt $bytes.Length -or
        [BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550) {
        throw "Invalid PE header: $Path"
    }
    $sectionCount = [BitConverter]::ToUInt16($bytes, $pe + 6)
    $optionalSize = [BitConverter]::ToUInt16($bytes, $pe + 20)
    $optional = $pe + 24
    $magic = [BitConverter]::ToUInt16($bytes, $optional)
    if ($magic -eq 0x20B) { $directory = $optional + 112 }
    elseif ($magic -eq 0x10B) { $directory = $optional + 96 }
    else { throw "Unsupported PE optional header: $Path" }
    $importRva = [BitConverter]::ToUInt32($bytes, $directory + 8)
    if ($importRva -eq 0) { return }

    $sections = for ($i = 0; $i -lt $sectionCount; $i++) {
        $offset = $optional + $optionalSize + $i * 40
        [PSCustomObject]@{
            VirtualSize = [BitConverter]::ToUInt32($bytes, $offset + 8)
            VirtualAddress = [BitConverter]::ToUInt32($bytes, $offset + 12)
            RawSize = [BitConverter]::ToUInt32($bytes, $offset + 16)
            RawOffset = [BitConverter]::ToUInt32($bytes, $offset + 20)
        }
    }
    $toOffset = {
        param([uint32]$rva)
        foreach ($section in $sections) {
            if ($rva -ge $section.VirtualAddress -and
                $rva -lt $section.VirtualAddress + [Math]::Max($section.VirtualSize, $section.RawSize)) {
                return [int]($section.RawOffset + $rva - $section.VirtualAddress)
            }
        }
        throw "Unmapped PE address in: $Path"
    }
    $descriptor = & $toOffset $importRva
    while ($descriptor + 20 -le $bytes.Length) {
        $nameRva = [BitConverter]::ToUInt32($bytes, $descriptor + 12)
        if ($nameRva -eq 0) { return }
        $start = & $toOffset $nameRva
        $end = $start
        while ($end -lt $bytes.Length -and $bytes[$end] -ne 0) { $end++ }
        if ($end -eq $bytes.Length) { throw "Unterminated PE import name: $Path" }
        [Text.Encoding]::ASCII.GetString($bytes, $start, $end - $start)
        $descriptor += 20
    }
    throw "Unterminated PE import table: $Path"
}
