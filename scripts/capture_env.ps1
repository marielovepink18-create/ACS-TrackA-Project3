# Capture the hardware/software environment for the report's Methodology section.
# Run from the repo root in PowerShell:
#   powershell -ExecutionPolicy Bypass -File scripts\capture_env.ps1
param([string]$OutFile = "data\env\environment.txt")
New-Item -ItemType Directory -Force -Path (Split-Path $OutFile) | Out-Null

function Section($title, $script) {
    "`n===== $title =====" | Out-File $OutFile -Append -Encoding utf8
    try { & $script | Out-String | Out-File $OutFile -Append -Encoding utf8 }
    catch { "(failed: $_)" | Out-File $OutFile -Append -Encoding utf8 }
}

"Captured: $(Get-Date -Format s)" | Out-File $OutFile -Encoding utf8

Section "Computer"   { Get-CimInstance Win32_ComputerSystem | Format-List Manufacturer, Model, TotalPhysicalMemory, NumberOfLogicalProcessors }
Section "CPU"        { Get-CimInstance Win32_Processor | Format-List Name, NumberOfCores, NumberOfLogicalProcessors, MaxClockSpeed, CurrentClockSpeed, L2CacheSize, L3CacheSize, VirtualizationFirmwareEnabled }
Section "CPU caches (KB; Level 3=L1, 4=L2, 5=L3)" { Get-CimInstance Win32_CacheMemory | Format-Table Purpose, Level, InstalledSize, Associativity -AutoSize }
Section "Memory modules" { Get-CimInstance Win32_PhysicalMemory | Format-Table Manufacturer, Capacity, Speed, ConfiguredClockSpeed -AutoSize }
Section "OS"         { Get-CimInstance Win32_OperatingSystem | Format-List Caption, Version, BuildNumber, OSArchitecture, FreePhysicalMemory }
Section "Power plan" { powercfg /getactivescheme }
Section "On battery or AC" { Get-CimInstance Win32_Battery | Format-List BatteryStatus, EstimatedChargeRemaining }
Section "Free disk space" { Get-Volume | Where-Object DriveLetter | Format-Table DriveLetter, FileSystem, Size, SizeRemaining -AutoSize }
Section "Compiler"   { if (Test-Path data\env\compiler.txt) { Get-Content data\env\compiler.txt } else { "run scripts\build.ps1 first" } }
Section "Python"     { python --version; python -c "import pandas, numpy, matplotlib; print('pandas', pandas.__version__, 'numpy', numpy.__version__, 'matplotlib', matplotlib.__version__)" }
Section "Top CPU processes right now (background load)" { Get-Process | Sort-Object CPU -Descending | Select-Object -First 12 Name, CPU, WorkingSet | Format-Table -AutoSize }
Write-Host "Wrote $OutFile"
