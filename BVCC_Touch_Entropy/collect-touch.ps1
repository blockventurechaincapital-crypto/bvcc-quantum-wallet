# Records the BVCC Touch Sampler's output to a text file (Windows PowerShell).
# Every run APPENDS to the file, so the samples can be collected over several sessions.
# Stop with Ctrl+C; the lines already received stay in the file.
#
#   cd <repository>\BVCC_Touch_Entropy
#   powershell -ExecutionPolicy Bypass -File collect-touch.ps1 -Port COM3
#
# Close Arduino Serial Monitor and the web console first: only one program can own the port.
param(
    [string]$Port = "COM3",
    [string]$OutFile = "data\touch-samples.txt"
)
$ErrorActionPreference = "Stop"
$dir = Split-Path -Parent $OutFile
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
$path = Join-Path (Get-Location) $OutFile

$serial = New-Object System.IO.Ports.SerialPort $Port, 115200, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
$serial.Handshake = [System.IO.Ports.Handshake]::None
$serial.DtrEnable = $false   # no auto-reset of the ESP32 on open
$serial.RtsEnable = $false
$serial.NewLine = "`n"
$serial.ReadTimeout = 1000
$serial.ReadBufferSize = 65536
$serial.Open()
$writer = New-Object System.IO.StreamWriter($path, $true)
$writer.AutoFlush = $true
$count = 0
Write-Host "Recording to $path. Move your finger in the box on the device; Ctrl+C to stop."
try {
    $writer.WriteLine("# run " + (Get-Date -Format "yyyy-MM-ddTHH:mm:ssK"))
    while ($true) {
        try { $line = $serial.ReadLine().TrimEnd("`r") } catch [System.TimeoutException] { continue }
        if ($line.StartsWith("S ")) {
            $writer.WriteLine($line)
            $count++
            if ($count % 200 -eq 0) { Write-Host "  $count samples this run" }
        } elseif ($line.StartsWith("SESSION ") -or $line.StartsWith("BVCC_TOUCH_SAMPLER")) {
            $writer.WriteLine($line)
            Write-Host "  device: $line"
        }
    }
} finally {
    $writer.Close()
    $serial.Close()
    Write-Host "Saved $count samples this run to $path."
}
