@echo off
rem Step 1b: convert /Game/PCGTest/L_AtlasPCG to World Partition with the classic RuntimeSpatialHash
rem (grids from Content/PCGTest/L_AtlasPCG.ini written by s01_level.py). The editor may stay open
rem on another map. Log: <project>\Saved\Logs\PCGTest_Convert.log
if not defined COH_PROJECT set "COH_PROJECT=C:\UnrealProjects\COHREBORN"
if not defined UE_ROOT set "UE_ROOT=C:\Program Files\Epic Games\UE_5.8"
"%UE_ROOT%\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "%COH_PROJECT%\COHREBORN.uproject" -run=WorldPartitionConvertCommandlet /Game/PCGTest/L_AtlasPCG -AllowCommandletRendering -unattended -nop4 -nosplash -log=PCGTest_Convert.log
echo exit %ERRORLEVEL%
