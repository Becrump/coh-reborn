# Watch for Fab kits Robert downloads: new VaultCache packs get their Content copied into CoHCityPCG\Content;
# kits that land in CitySample_Original / HeroCityWorld Content are copied too (never deleted at the source).
param([int]$Minutes = 240)
$vault = "C:\ProgramData\Epic\EpicGamesLauncher\VaultCache"
$dst = "G:\Projects\CoHCityPCG\Content"
$log = "C:\Users\rtcru\ClaudeProjects\COHReborn\exports\citypcg\kits.log"
$others = "G:\Projects\CitySample_Original\Content","G:\Projects\HeroCityWorld\Content"
$seenV = @{}; Get-ChildItem $vault -Directory | ForEach-Object { $seenV[$_.Name] = 1 }
$seenO = @{}; foreach ($o in $others) { Get-ChildItem $o -Directory | ForEach-Object { $seenO[$_.FullName] = 1 } }
$seenD = @{}; Get-ChildItem $dst -Directory | ForEach-Object { $seenD[$_.Name] = 1 }
"start $(Get-Date)" | Add-Content $log
$t0 = Get-Date
while (((Get-Date) - $t0).TotalMinutes -lt $Minutes) {
  foreach ($v in Get-ChildItem $vault -Directory) {
    if ($seenV[$v.Name]) { continue }
    $c = Join-Path $v.FullName "data\Content"
    if (-not (Test-Path $c)) { continue }
    # wait until the download stops growing
    $s1 = (Get-ChildItem $v.FullName -Recurse -File | Measure-Object Length -Sum).Sum; Start-Sleep 60
    $s2 = (Get-ChildItem $v.FullName -Recurse -File | Measure-Object Length -Sum).Sum
    if ($s1 -ne $s2) { continue }
    foreach ($pack in Get-ChildItem $c -Directory) {
      robocopy $pack.FullName (Join-Path $dst $pack.Name) /E /R:1 /W:1 /NFL /NDL /NP | Out-Null
      "$(Get-Date) vault $($v.Name) -> Content\$($pack.Name) {0:N2} GB" -f ($s2/1GB) | Add-Content $log
    }
    $seenV[$v.Name] = 1
  }
  foreach ($o in $others) {
    foreach ($d in Get-ChildItem $o -Directory) {
      if ($seenO[$d.FullName]) { continue }
      robocopy $d.FullName (Join-Path $dst $d.Name) /E /R:1 /W:1 /NFL /NDL /NP | Out-Null
      "$(Get-Date) landed in $o -> copied Content\$($d.Name)" | Add-Content $log
      $seenO[$d.FullName] = 1
    }
  }
  foreach ($d in Get-ChildItem $dst -Directory) {
    if (-not $seenD[$d.Name]) { "$(Get-Date) new folder in CoHCityPCG Content: $($d.Name)" | Add-Content $log; $seenD[$d.Name] = 1 }
  }
  Start-Sleep 90
}
"end $(Get-Date)" | Add-Content $log
