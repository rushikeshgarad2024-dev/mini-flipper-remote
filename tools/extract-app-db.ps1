# Extract full button database from Flipper-IRDB -> JSON for the phone app
param(
  [string]$Root,
  [string]$OutFile,
  [int]$MaxButtonsPerBrand = 80
)

$protoMap = @{
  'NEC'        = 7     # decode_type_t NEC
  'NECext'     = 7
  'NEC42'      = 7
  'NEC42ext'   = 7
  'Samsung32'  = 19    # SAMSUNG
  'SIRC'       = 23    # SONY
  'SIRC15'     = 23
  'SIRC20'     = 23
  'RC5'        = 16
  'RC5X'       = 16
  'RC6'        = 17
  'Kaseikyo'   = 10    # PANASONIC
  'Panasonic'  = 10
  'LG'         = 6
}

function Parse-HexBytes([string]$s) {
  $bytes = $s.Trim().Split(' ') | Where-Object { $_ -match '^[0-9A-Fa-f]{2}$' } | ForEach-Object { [Convert]::ToInt32($_, 16) }
  if (-not $bytes) { return $null }
  $v = $bytes[0]
  if ($bytes.Count -ge 2) { $v = $v -bor ($bytes[1] -shl 8) }
  return $v
}

$types = @(@('TVs','TV'), @('Projectors','Projector'), @('Cable_Boxes','Set Top Box'))
$db = [ordered]@{}

foreach ($pair in $types) {
  $dir = Join-Path $Root $pair[0]
  if (-not (Test-Path $dir)) { continue }
  $brands = [ordered]@{}
  Get-ChildItem $dir -Directory -ErrorAction SilentlyContinue | ForEach-Object {
    $brandDir = $_
    $codes = [ordered]@{}
    Get-ChildItem $brandDir.FullName -Recurse -Filter *.ir -ErrorAction SilentlyContinue | ForEach-Object {
      $lines = Get-Content $_.FullName -ErrorAction SilentlyContinue
      $curName = $null; $proto = $null; $addr = $null; $cmd = $null; $type = $null
      foreach ($line in $lines) {
        if ($line -match '^name:\s*(.+)$') {
          if ($curName -and $type -eq 'parsed' -and $proto -and $addr -and $cmd) {
            $mapped = $protoMap[$proto]
            if ($null -ne $mapped -and -not $codes.Contains($curName) -and $codes.Count -lt $MaxButtonsPerBrand) {
              $a = Parse-HexBytes $addr; $c = Parse-HexBytes $cmd
              if ($null -ne $a -and $null -ne $c) { $codes[$curName] = @($mapped, $a, $c) }
            }
          }
          $curName = $Matches[1].Trim(); $proto = $null; $addr = $null; $cmd = $null; $type = $null
        }
        elseif ($line -match '^type:\s*(.+)$')     { $type  = $Matches[1].Trim() }
        elseif ($line -match '^protocol:\s*(.+)$') { $proto = $Matches[1].Trim() }
        elseif ($line -match '^address:\s*(.+)$')  { $addr  = $Matches[1].Trim() }
        elseif ($line -match '^command:\s*(.+)$')  { $cmd   = $Matches[1].Trim() }
      }
    }
    if ($codes.Count -gt 0) {
      $list = @()
      foreach ($kv in $codes.GetEnumerator()) {
        $list += [ordered]@{ n = $kv.Key; p = $kv.Value[0]; a = $kv.Value[1]; c = $kv.Value[2] }
      }
      $brands[$brandDir.Name] = $list
    }
  }
  $db[$pair[1]] = $brands
}

$json = $db | ConvertTo-Json -Depth 8 -Compress
Set-Content -Path $OutFile -Value $json -Encoding UTF8
Write-Output ("Wrote $OutFile (" + [math]::Round((Get-Item $OutFile).Length / 1KB) + " KB)")
foreach ($k in $db.Keys) { Write-Output ("$k : $($db[$k].Count) brands") }
