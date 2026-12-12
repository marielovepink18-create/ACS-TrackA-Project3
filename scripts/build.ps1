# Build build\amf_bench.exe and build\amf_tests.exe with g++ (CLion's bundled MinGW is found automatically).
# Run from the repo root:   powershell -ExecutionPolicy Bypass -File scripts\build.ps1
# Optional: -Gpp "C:\path\to\g++.exe"
param([string]$Gpp = "")

function Find-Gpp {
    $cmd = Get-Command g++ -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $roots = @("C:\Program Files\JetBrains", "C:\Program Files (x86)\JetBrains",
               "$env:LOCALAPPDATA\Programs", "$env:LOCALAPPDATA\JetBrains\Toolbox\apps")
    foreach ($r in $roots) {
        if (-not (Test-Path $r)) { continue }
        $hit = Get-ChildItem -Path $r -Filter g++.exe -Recurse -ErrorAction SilentlyContinue |
               Where-Object { $_.FullName -match "mingw" } | Sort-Object FullName -Descending | Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    foreach ($p in @("C:\msys64\ucrt64\bin\g++.exe", "C:\msys64\mingw64\bin\g++.exe", "C:\MinGW\bin\g++.exe")) {
        if (Test-Path $p) { return $p }
    }
    return $null
}

if ($Gpp -eq "") { $Gpp = Find-Gpp }
if (-not $Gpp -or -not (Test-Path $Gpp)) {
    Write-Error "g++ not found. In CLion it is usually under <CLion folder>\bin\mingw\bin\g++.exe. Pass it with -Gpp."
    exit 1
}
Write-Host "Using $Gpp"
& $Gpp --version | Select-Object -First 1

# MinGW's bin folder must be on PATH while compiling (as.exe / ld.exe live there).
$binDir = Split-Path $Gpp
$env:PATH = $binDir + ";" + $env:PATH
New-Item -ItemType Directory -Force -Path build, data\env | Out-Null

# -march=native: use this CPU's instructions (built and run on the same laptop).
# -Wa,-muse-unaligned-vector-move: MinGW only aligns the stack to 16 bytes; with -march=native the compiler may use
#   32-byte AVX moves for spills, which crash on Windows without this assembler option.
# No -D defines here (PowerShell mangles quoted defines); the printf setting is in the source files instead.
$common = @("-O2", "-std=c++17", "-march=native", "-Wa,-muse-unaligned-vector-move", "-pthread", "-Wall")

# Link variants, tried in order until both programs build AND start. Some MinGW builds (e.g. CLion 2026's GCC 15)
# have static runtime libraries that fail to link with -static -pthread (undefined __intrinsic_setjmpex /
# __ms_vsnprintf); then the runtime is linked as DLLs and those DLLs are copied next to the .exe files.
$variants = @(
    @{ name = "static";               link = @("-static");                             dlls = @() },
    @{ name = "static-libstdc++";     link = @("-static-libgcc", "-static-libstdc++"); dlls = @("libwinpthread-1.dll") },
    @{ name = "dynamic + local DLLs"; link = @();                                      dlls = @("libstdc++-6.dll", "libgcc_s_seh-1.dll", "libwinpthread-1.dll") }
)

function Build-One($src, $out, $link) {
    if (Test-Path $out) { Remove-Item $out -Force }
    $gargs = $common + @($src, "-o", $out) + $link
    & $Gpp @gargs | Out-Host
    return (($LASTEXITCODE -eq 0) -and (Test-Path $out))
}

$chosen = $null
foreach ($v in $variants) {
    Write-Host "`n--- trying link variant: $($v.name) ---"
    foreach ($d in $v.dlls) { if (Test-Path "$binDir\$d") { Copy-Item "$binDir\$d" build\ -Force } }
    if (-not (Build-One "src\bench.cpp" "build\amf_bench.exe" $v.link)) { continue }
    if (-not (Build-One "src\tests.cpp" "build\amf_tests.exe" $v.link)) { continue }
    & build\amf_bench.exe --help | Out-Null
    if ($LASTEXITCODE -ne 0) { Write-Host "built but does not start (exit $LASTEXITCODE)"; continue }
    $chosen = $v
    break
}
if (-not $chosen) { Write-Error "all link variants failed - send the messages above"; exit 1 }

$flags = (($common + $chosen.link) -join " ")
@("g++ path: $Gpp", "compiler: $((& $Gpp --version | Select-Object -First 1))", "link variant: $($chosen.name)",
  "flags: $flags") | Out-File data\env\compiler.txt -Encoding utf8
Get-Content data\env\compiler.txt
Write-Host "`nBuilt build\amf_bench.exe and build\amf_tests.exe"
Write-Host "Check them now:  .\build\amf_tests.exe"
