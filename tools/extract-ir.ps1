# Extract Power + Channel-Up IR codes from Flipper-IRDB .ir files -> C++ header
param(
  [string]$Root,       # folder with TVs / Projectors / Set Top Boxes etc.
  [string]$OutFile,    # generated .h path
  [int]$MaxPerType = 60
)

$protoMap = @{
  'NEC'        = 'NEC'
  'NECext'     = 'NEC'
  'NEC42'      = 'NEC'
  'NEC42ext'   = 'NEC'
  'Samsung32'  = 'SAMSUNG'
  'SIRC'       = 'SONY'
  'SIRC15'     = 'SONY'
  'SIRC20'     = 'SONY'
  'RC5'        = 'RC5'
  'RC5X'       = 'RC5'
  'RC6'        = 'RC6'
  'Kaseikyo'   = 'PANASONIC'
  'Panasonic'  = 'PANASONIC'
  'LG'         = 'LG'
}

$powerRegex = '^(Power|POWER|Power on/off|Power toggle)$'
$chupRegex  = '^(Ch\+|CH\+|Channel Up|Channel\+|Ch up|CHUP|ChannelUp)$'

function Parse-HexBytes([string]$s) {
  $bytes = $s.Trim().Split(' ') | Where-Object { $_ -match '^[0-9A-Fa-f]{2}$' } | ForEach-Object { [Convert]::ToInt32($_, 16) }
  if (-not $bytes) { return $null }
  $v = $bytes[0]
  if ($bytes.Count -ge 2) { $v = $v -bor ($bytes[1] -shl 8) }
  return $v
}

function Extract-Folder([string]$folder, [string]$nameRegex) {
  $seen = @{}
  $rows = @()
  Get-ChildItem $folder -Recurse -Filter *.ir -ErrorAction SilentlyContinue | ForEach-Object {
    $brand = $_.Directory.Name
    $lines = Get-Content $_.FullName -ErrorAction SilentlyContinue
    $curName = $null; $proto = $null; $addr = $null; $cmd = $null; $type = $null
    foreach ($line in $lines) {
      if ($line -match '^name:\s*(.+)$') {
        if ($curName -match $nameRegex -and $type -eq 'parsed' -and $proto -and $addr -and $cmd) {
          $mapped = $protoMap[$proto]
          if ($mapped) {
            $a = Parse-HexBytes $addr; $c = Parse-HexBytes $cmd
            if ($null -ne $a -and $null -ne $c) {
              $key = "$mapped|$a|$c"
              if (-not $seen.ContainsKey($key)) {
                $seen[$key] = $true
                $rows += [pscustomobject]@{ Brand = $brand; Proto = $mapped; Addr = $a; Cmd = $c }
              }
            }
          }
        }
        $curName = $Matches[1].Trim(); $proto = $null; $addr = $null; $cmd = $null; $type = $null
      }
      elseif ($line -match '^type:\s*(.+)$')     { $type  = $Matches[1].Trim() }
      elseif ($line -match '^protocol:\s*(.+)$') { $proto = $Matches[1].Trim() }
      elseif ($line -match '^address:\s*(.+)$')  { $addr  = $Matches[1].Trim() }
      elseif ($line -match '^command:\s*(.+)$')  { $cmd   = $Matches[1].Trim() }
    }
    if ($curName -match $nameRegex -and $type -eq 'parsed' -and $proto -and $addr -and $cmd) {
      $mapped = $protoMap[$proto]
      if ($mapped) {
        $a = Parse-HexBytes $addr; $c = Parse-HexBytes $cmd
        if ($null -ne $a -and $null -ne $c) {
          $key = "$mapped|$a|$c"
          if (-not $seen.ContainsKey($key)) {
            $seen[$key] = $true
            $rows += [pscustomobject]@{ Brand = $brand; Proto = $mapped; Addr = $a; Cmd = $c }
          }
        }
      }
    }
  }
  # max 2 codes per brand, then cap total
  return @($rows | Group-Object Brand | ForEach-Object { $_.Group | Select-Object -First 2 } | Select-Object -First $MaxPerType)
}

$results = @()
$folders = @(@('TVs','TV'), @('Projectors','PROJECTOR'), @('Cable_Boxes','STB'), @('ACs','AC'))
foreach ($pair in $folders) {
  $dir = Join-Path $Root $pair[0]
  if (Test-Path $dir) {
    $rows = Extract-Folder $dir $powerRegex
    $results += @{ Type = $pair[1]; Rows = $rows }
    if ($pair[1] -ne 'AC') {
      $rowsCh = Extract-Folder $dir $chupRegex
      $results += @{ Type = "$($pair[1])Ch"; Rows = $rowsCh }
    }
  }
}

$out = @()
$out += '// Generated from Flipper-IRDB - Power and Ch+ codes per brand'
$out += '#pragma once'
$out += '#include <stdint.h>'
$out += 'struct LibCode { const char *brand; uint8_t proto; uint16_t addr; uint16_t cmd; };'
foreach ($r in $results) {
  $var = 'lib' + $r.Type
  $out += "const LibCode $var[] = {"
  if ($r.Rows.Count -eq 0) { $out += '  { "", 0, 0, 0 },' }
  foreach ($row in $r.Rows) {
    $out += ('  {{ "{0}", {1}, 0x{2:X}, 0x{3:X} }},' -f $row.Brand, $row.Proto, $row.Addr, $row.Cmd)
  }
  $out += '};'
  $out += "const unsigned int ${var}Count = $($r.Rows.Count);"
}
Set-Content -Path $OutFile -Value ($out -join "`n") -Encoding UTF8
Write-Output ("Wrote $OutFile")
foreach ($r in $results) { Write-Output ("$($r.Type): $($r.Rows.Count) codes") }
