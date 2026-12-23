# Records the BVCC S3 Entropy test (sketch BVCC_S3_Entropy) to data\ (Windows PowerShell).
#   1. Hardware RNG: $Blocks blocks of 32 KiB of esp_fill_random output (31 = 1,015,808 bytes).
#   2. Touch: the samples of $Sessions touch sessions, as the wallet's touch step accepts them.
# Everything it records is public test data: none of it is ever a seed.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File medir-entropia-s3.ps1 -Port COM5
param(
    [string]$Port = "COM5",
    [int]$Blocks = 31,
    [int]$Sessions = 10
)
$ErrorActionPreference = "Stop"
$base = Split-Path -Parent $MyInvocation.MyCommand.Path
$data = Join-Path $base "data"
New-Item -ItemType Directory -Force -Path $data | Out-Null
$stamp = Get-Date -Format "yyyyMMdd_HHmmss"
$rngPath = Join-Path $data "rng-$stamp.txt"
$touchPath = Join-Path $data "touch-$stamp.txt"

function Open-Board {
    # The board re-enumerates after flashing, so the port may need a few seconds.
    for ($i = 0; $i -lt 40; $i++) {
        try {
            $s = New-Object System.IO.Ports.SerialPort $Port, 115200, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
            $s.Handshake = [System.IO.Ports.Handshake]::None
            $s.DtrEnable = $false   # no reset of the board on open
            $s.RtsEnable = $false
            $s.NewLine = "`n"
            $s.ReadBufferSize = 1048576
            $s.ReadTimeout = 500
            $s.Open()
            return $s
        } catch { Start-Sleep -Milliseconds 500 }
    }
    throw "No se puede abrir $Port. Cierra el monitor y cualquier programa que use la placa."
}

function Read-BoardLine($s) {
    try { return $s.ReadLine().TrimEnd("`r") } catch [System.TimeoutException] { return $null }
}

$serial = Open-Board
try {
    Write-Host "Conectado a $Port. Comprobando la placa..."
    $ok = $false
    for ($i = 0; $i -lt 30 -and -not $ok; $i++) {
        $serial.DiscardInBuffer()
        $serial.Write("PING`n")
        $until = (Get-Date).AddSeconds(1)
        while ((Get-Date) -lt $until) {
            $l = Read-BoardLine $serial
            if ($l -and $l.StartsWith("PONG BVCC_S3_ENTROPY")) { $ok = $true; break }
        }
    }
    if (-not $ok) { throw "La placa no responde. Comprueba que la prueba de entropía está grabada y vuelve a ejecutarlo." }

    Write-Host ""
    Write-Host "1/2 Generador aleatorio del chip: $Blocks bloques de 32 KB. No hace falta tocar nada."
    $w = New-Object System.IO.StreamWriter($rngPath, $false)
    try {
        $w.WriteLine("# BVCC S3 hardware RNG, esp_fill_random, entropy source on from startup. PUBLIC TEST DATA, never a seed. $stamp")
        $k = 0
        $fails = 0
        $serial.ReadTimeout = 3000
        while ($k -lt $Blocks) {
            $serial.Write("RNG $k`n")
            $lines = New-Object System.Collections.Generic.List[string]
            $good = $false
            while ($true) {
                $l = Read-BoardLine $serial
                if ($null -eq $l) { break }
                if ($l.StartsWith("R ")) { $lines.Add($l) }
                elseif ($l -eq "RNG_BLOCK_END $k lines=1024") { $good = ($lines.Count -eq 1024); break }
            }
            if ($good) {
                for ($i = 0; $i -lt 1024; $i++) {
                    $p = $lines[$i].Split(' ')
                    if ($p.Count -ne 4 -or $p[1] -ne "$k" -or $p[2] -ne "$i" -or $p[3] -notmatch '^[0-9a-f]{64}$') { $good = $false; break }
                }
            }
            if ($good) {
                foreach ($l in $lines) { $w.WriteLine($l.Substring($l.LastIndexOf(' ') + 1)) }
                $k++
                $fails = 0
                Write-Host ("  bloque {0}/{1}" -f $k, $Blocks)
            } else {
                # A block with a lost line is discarded whole; the next request gives new bytes.
                $fails++
                if ($fails -ge 5) { throw "El bloque $k ha llegado incompleto 5 veces seguidas." }
                Write-Host "  bloque $k incompleto: se descarta y se pide otro"
                Start-Sleep -Seconds 1
                $serial.DiscardInBuffer()
            }
        }
    } finally { $w.Close() }

    Write-Host ""
    Write-Host "2/2 Toque: mueve el dedo dentro del recuadro dorado de la pantalla, como al crear una cartera."
    Write-Host "    Son $Sessions sesiones de 15 segundos de movimiento. Si levantas el dedo, se pausa."
    $t = New-Object System.IO.StreamWriter($touchPath, $false)
    $t.AutoFlush = $true
    $count = 0
    try {
        $t.WriteLine("# run $stamp BOARD=S3_35")
        $serial.ReadTimeout = 1000
        $serial.Write("TOUCH $Sessions`n")
        while ($true) {
            $l = Read-BoardLine $serial
            if ($null -eq $l) { continue }
            if ($l.StartsWith("S ")) {
                $t.WriteLine($l)
                $count++
            } elseif ($l.StartsWith("SESSION ") -or $l.StartsWith("BVCC_TOUCH_SAMPLER")) {
                $t.WriteLine($l)
                Write-Host "  $l"
            } elseif ($l.StartsWith("TOUCH_DONE")) {
                $t.WriteLine($l)
                Write-Host "  $l"
                break
            }
        }
    } finally {
        $t.Close()
        Write-Host "  $count muestras de toque guardadas."
    }

    Write-Host ""
    Write-Host "LISTO. Guardado en:"
    Write-Host "  $rngPath"
    Write-Host "  $touchPath"
    Write-Host "Avisa a Claude. Para volver a la cartera de la S3, grábala con grabar-s3.bat."
} finally {
    $serial.Close()
}
