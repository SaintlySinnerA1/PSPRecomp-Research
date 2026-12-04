# From a fresh start: skip intro, Load Game -> Terminal -> Start Battle -> Training, past the tutorial popups.
param([int]$BootWait = 22)
$live = $PSScriptRoot
$p = Join-Path $live "press.ps1"
Start-Sleep $BootWait
& $p -Seq "start,300;wait,4000"            # skip intro movie
& $p -Seq "start,300;wait,1500"            # press start
& $p -Seq "down,150;wait,400;cross,150;wait,1200;cross,150;wait,4000"   # Load Game -> Single Player -> Terminal
& $p -Seq "cross,150;wait,2500;cross,150;wait,25000"                     # Start Battle -> Training, wait for load
& $p -Seq "cross,150;wait,1500;cross,150;wait,1500;cross,150;wait,1500;cross,150;wait,1500"   # tutorial -> key config
& $p -Seq "triangle,150;wait,2000;triangle,150;wait,2500"                # back out of key config / control type
& $p -Seq "cross,150;wait,1500;cross,150;wait,1500;cross,150;wait,2000" -Shot nav_training
