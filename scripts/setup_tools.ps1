<#
.SYNOPSIS
    Verifies or installs stock, unaltered external tools pinned in tools-manifest.json.
.DESCRIPTION
    Downloads archives strictly into the gitignored toolchains/ directory, verifies
    cryptographic checksums against tools-manifest.json, and never modifies upstream
    binaries or commits them to Git.
.PARAMETER VerifyOnly
    Only check existing installations and PATH without downloading or installing.
.PARAMETER InstallDir
    Override installation directory (defaults to manifest installDir, i.e., toolchains/).
.PARAMETER Tools
    Subset of tools to process: all, qt6, calculix, oidn, cadmpeg, kicad, kicad-libraries, openfoam, speech, rp2040js, esp32sim, mesa, renode, nsis. "all" leaves
    out mesa, a software OpenGL for running the tests on computers without a graphics card, renode, which only the
    simulation of ARM and RISC-V chips needs, and nsis, which makes the Windows installer. esp32sim includes the start
    programs of the ESP32 chips, and building with it needs Rust.
#>
[CmdletBinding()]
param(
    [switch]$VerifyOnly,
    [string]$InstallDir = "",
    [ValidateSet("all", "qt6", "calculix", "oidn", "cadmpeg", "kicad", "kicad-libraries", "openfoam", "speech", "rp2040js", "esp32sim", "mesa", "renode", "nsis")]
    [string[]]$Tools = @("all")
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$ManifestPath = Join-Path $RepoRoot "tools-manifest.json"

if (-not (Test-Path $ManifestPath)) {
    throw "Manifest not found: $ManifestPath"
}

$Manifest = Get-Content $ManifestPath -Raw | ConvertFrom-Json
if ([string]::IsNullOrWhiteSpace($InstallDir)) {
    $InstallDir = Join-Path $RepoRoot $Manifest.installDir
}
$DownloadsDir = Join-Path $InstallDir "_downloads"

$Selected = if ($Tools -contains "all") { @("qt6", "calculix", "oidn", "cadmpeg", "kicad", "kicad-libraries", "openfoam", "speech", "rp2040js", "esp32sim") } else { $Tools }

# A server that is busy for a moment does not stop the setup. Windows PowerShell 5 has no retry of its own.
function Save-Download {
    param([string]$Uri, [string]$OutFile, [string]$UserAgent)
    $options = @{ Uri = $Uri; OutFile = $OutFile; UseBasicParsing = $true }
    if ($UserAgent) { $options.UserAgent = $UserAgent }
    for ($try = 1; ; $try++) {
        try {
            Invoke-WebRequest @options
            return
        } catch {
            if ($try -ge 4) { throw }
            Write-Host "  [RETRY] $($_.Exception.Message)"
            Start-Sleep -Seconds (10 * $try)
        }
    }
}

function Test-Checksum {
    param(
        [Parameter(Mandatory)][string]$FilePath,
        [Parameter(Mandatory)][string]$Algorithm,
        [Parameter(Mandatory)][string]$Expected
    )
    if ($Algorithm -ne 'sha256') {
        throw "Unsupported checksum algorithm: $Algorithm"
    }
    $actual = (Get-FileHash -Path $FilePath -Algorithm $Algorithm.ToUpperInvariant()).Hash.ToLowerInvariant()
    $want = $Expected.ToLowerInvariant()
    if ($actual -ne $want) {
        throw "Checksum mismatch for $FilePath ($Algorithm): expected $want, got $actual"
    }
    Write-Host "  [OK] Verified $Algorithm checksum for $(Split-Path -Leaf $FilePath)" -ForegroundColor Green
}

function Ensure-Dir {
    param([string]$Path)
    if (-not (Test-Path $Path)) {
        New-Item -ItemType Directory -Path $Path -Force | Out-Null
    }
}

Write-Host "SPARK3D External Tool Setup (Windows x64)" -ForegroundColor Cyan
Write-Host "  Manifest   : $ManifestPath"
Write-Host "  InstallDir : $InstallDir"
Write-Host "  VerifyOnly : $VerifyOnly"
Write-Host ""

$Failures = 0

# --- Qt 6 ---
if ($Selected -contains "qt6") {
    $qt = $Manifest.tools.qt6
    $plat = $qt.platforms."windows-x64"
    $qtPrefix = Join-Path $InstallDir $plat.expectedSubdir
    $qtMarker = Join-Path $qtPrefix $plat.verifyFile
    Write-Host "==> Qt $($qt.version) ($($qt.components -join ', '))" -ForegroundColor Yellow

    if ((Test-Path $qtMarker) -or ($env:Qt6_DIR -and (Test-Path $env:Qt6_DIR))) {
        $loc = if (Test-Path $qtMarker) { $qtPrefix } else { $env:Qt6_DIR }
        Write-Host "  [OK] Found Qt 6 installation at $loc" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] Qt $($qt.version) not found at $qtPrefix (or Qt6_DIR)" -ForegroundColor Red
        $Failures++
    } else {
        $aqt = Get-Command aqt -ErrorAction SilentlyContinue
        if (-not $aqt) {
            Write-Host "  [INFO] aqtinstall ($($qt.installer.version)) not found on PATH." -ForegroundColor DarkYellow
            Write-Host "  [INFO] Install with: pip install aqtinstall==$($qt.installer.version)"
            Write-Host "  [INFO] Then re-run scripts/setup_tools.ps1 -Tools qt6"
            $Failures++
        } else {
            $qtOut = Join-Path $InstallDir "qt"
            Ensure-Dir $qtOut
            $argsList = @(
                "install-qt", $plat.aqtHost, $plat.aqtTarget, $qt.version, $plat.aqtArch,
                "--outputdir", $qtOut,
                "--modules"
            ) + $plat.aqtModules
            Write-Host "  [RUN] aqt $($argsList -join ' ')"
            & aqt @argsList
            if ($LASTEXITCODE -ne 0) {
                throw "aqtinstall failed with exit code $LASTEXITCODE"
            }
            Write-Host "  [OK] Installed Qt $($qt.version) into $qtOut" -ForegroundColor Green
        }
    }
}

# --- CalculiX (ccx) ---
if ($Selected -contains "calculix") {
    $ccx = $Manifest.tools.calculix
    $plat = $ccx.platforms."windows-x64"
    $ccxDir = Join-Path $InstallDir $plat.expectedSubdir
    $ccxExe = Get-ChildItem -Path $ccxDir -Recurse -Filter $plat.verifyExe -ErrorAction SilentlyContinue | Select-Object -First 1
    Write-Host "==> CalculiX $($ccx.version) (ccx)" -ForegroundColor Yellow

    if ($ccxExe) {
        Write-Host "  [OK] Found $($ccxExe.FullName)" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] CalculiX $($ccx.version) not found in $ccxDir" -ForegroundColor Red
        $Failures++
    } else {
        Ensure-Dir $DownloadsDir
        Ensure-Dir $ccxDir
        $archivePath = Join-Path $DownloadsDir $plat.archiveName
        if (-not (Test-Path $archivePath)) {
            Write-Host "  [DOWNLOAD] $($plat.url)"
            Save-Download -Uri $plat.url -OutFile $archivePath
        }
        Test-Checksum -FilePath $archivePath -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        Write-Host "  [EXTRACT] $archivePath -> $ccxDir"
        Expand-Archive -Path $archivePath -DestinationPath $ccxDir -Force
        Write-Host "  [OK] CalculiX $($ccx.version) ready in $ccxDir" -ForegroundColor Green
    }
}

# --- Speech model (voice control) ---
if ($Selected -contains "speech") {
    $speech = $Manifest.tools.speech
    $plat = $speech.platforms.any
    $speechDir = Join-Path $InstallDir $plat.expectedSubdir
    $speechFile = Join-Path $speechDir $plat.verifyFile
    Write-Host "==> Speech model $($speech.version)" -ForegroundColor Yellow

    if (Test-Path $speechFile) {
        Write-Host "  [OK] Found $speechFile" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] Speech model not found at $speechFile" -ForegroundColor Red
        $Failures++
    } else {
        Ensure-Dir $speechDir
        Write-Host "  [DOWNLOAD] $($plat.url)"
        $ProgressPreference = "SilentlyContinue" # Drawing it slows the download down.
        Save-Download -Uri $plat.url -OutFile "$speechFile.part"
        Test-Checksum -FilePath "$speechFile.part" -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        Move-Item "$speechFile.part" $speechFile
    }
}

# --- Mesa (software OpenGL for tests) ---
if ($Selected -contains "mesa") {
    $mesa = $Manifest.tools.mesa
    $plat = $mesa.platforms."windows-x64"
    $mesaDir = Join-Path $InstallDir $plat.expectedSubdir
    $mesaMarker = Join-Path $mesaDir $plat.verifyFile
    Write-Host "==> Mesa $($mesa.version)" -ForegroundColor Yellow

    if (Test-Path $mesaMarker) {
        Write-Host "  [OK] Found $mesaMarker" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] Mesa $($mesa.version) not found in $mesaDir" -ForegroundColor Red
        $Failures++
    } else {
        Ensure-Dir $DownloadsDir
        Ensure-Dir $mesaDir
        $archivePath = Join-Path $DownloadsDir $plat.archiveName
        if (-not (Test-Path $archivePath)) {
            Write-Host "  [DOWNLOAD] $($plat.url)"
            Save-Download -Uri $plat.url -OutFile $archivePath
        }
        Test-Checksum -FilePath $archivePath -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        & 7z x -y "-o$mesaDir" $archivePath | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "7z failed with exit code $LASTEXITCODE" }
        if (-not (Test-Path $mesaMarker)) { throw "Mesa has no $($plat.verifyFile)" }
        Write-Host "  [OK] Mesa $($mesa.version) ready in $mesaDir" -ForegroundColor Green
    }
}

# --- NSIS (makes the Windows installer) ---
if ($Selected -contains "nsis") {
    $nsis = $Manifest.tools.nsis
    $plat = $nsis.platforms."windows-x64"
    $nsisDir = Join-Path $InstallDir $plat.expectedSubdir
    $nsisMarker = Join-Path $nsisDir $plat.verifyFile
    Write-Host "==> NSIS $($nsis.version)" -ForegroundColor Yellow

    if (Test-Path $nsisMarker) {
        Write-Host "  [OK] Found $nsisMarker" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] NSIS $($nsis.version) not found in $nsisDir" -ForegroundColor Red
        $Failures++
    } else {
        Ensure-Dir $DownloadsDir
        Ensure-Dir $nsisDir
        $archivePath = Join-Path $DownloadsDir $plat.archiveName
        if (-not (Test-Path $archivePath)) {
            Write-Host "  [DOWNLOAD] $($plat.url)"
            # SourceForge shows browsers a page instead of the file.
            Save-Download -Uri $plat.url -OutFile $archivePath -UserAgent "curl/8"
        }
        Test-Checksum -FilePath $archivePath -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        Expand-Archive -Path $archivePath -DestinationPath $nsisDir -Force
        if (-not (Test-Path $nsisMarker)) { throw "The archive has no $($plat.verifyFile)" }
        Write-Host "  [OK] NSIS $($nsis.version) ready in $nsisDir" -ForegroundColor Green
    }
}

# --- Open Image Denoise ---
if ($Selected -contains "oidn") {
    $oidn = $Manifest.tools.oidn
    $plat = $oidn.platforms."windows-x64"
    $oidnDir = Join-Path $InstallDir $plat.expectedSubdir
    $oidnMarker = Join-Path $oidnDir $plat.verifyFile
    Write-Host "==> Open Image Denoise $($oidn.version)" -ForegroundColor Yellow

    if (Test-Path $oidnMarker) {
        Write-Host "  [OK] Found $oidnMarker" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] Open Image Denoise $($oidn.version) not found in $oidnDir" -ForegroundColor Red
        $Failures++
    } else {
        Ensure-Dir $DownloadsDir
        Ensure-Dir $oidnDir
        $archivePath = Join-Path $DownloadsDir $plat.archiveName
        if (-not (Test-Path $archivePath)) {
            Write-Host "  [DOWNLOAD] $($plat.url)"
            Save-Download -Uri $plat.url -OutFile $archivePath
        }
        Test-Checksum -FilePath $archivePath -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        Expand-Archive -Path $archivePath -DestinationPath $oidnDir -Force
        if (-not (Test-Path $oidnMarker)) { throw "The archive has no $($plat.verifyFile)" }
        Write-Host "  [OK] Open Image Denoise $($oidn.version) ready in $oidnDir" -ForegroundColor Green
    }
}

# --- cadmpeg ---
if ($Selected -contains "cadmpeg") {
    $cadmpeg = $Manifest.tools.cadmpeg
    $plat = $cadmpeg.platforms."windows-x64"
    $cadmpegDir = Join-Path $InstallDir $plat.expectedSubdir
    $cadmpegMarker = Join-Path $cadmpegDir $plat.verifyFile
    Write-Host "==> cadmpeg $($cadmpeg.version)" -ForegroundColor Yellow

    if (Test-Path $cadmpegMarker) {
        Write-Host "  [OK] Found $cadmpegMarker" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] cadmpeg $($cadmpeg.version) not found in $cadmpegDir" -ForegroundColor Red
        $Failures++
    } else {
        Ensure-Dir $DownloadsDir
        Ensure-Dir $cadmpegDir
        $archivePath = Join-Path $DownloadsDir $plat.archiveName
        if (-not (Test-Path $archivePath)) {
            Write-Host "  [DOWNLOAD] $($plat.url)"
            Save-Download -Uri $plat.url -OutFile $archivePath
        }
        Test-Checksum -FilePath $archivePath -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        Expand-Archive -Path $archivePath -DestinationPath $cadmpegDir -Force
        if (-not (Test-Path $cadmpegMarker)) { throw "The archive has no $($plat.verifyFile)" }
        Write-Host "  [OK] cadmpeg $($cadmpeg.version) ready in $cadmpegDir" -ForegroundColor Green
    }
}

# --- What simulates the chips of a Raspberry Pi Pico and of ESP32 boards ---
$chipTools = @()
if ($Selected -contains "rp2040js") { $chipTools += "rp2040js" }
if ($Selected -contains "esp32sim") { $chipTools += "esp32sim", "esp-rom-elfs" }
foreach ($name in $chipTools) {
    $tool = $Manifest.tools.$name
    $plat = $tool.platforms.any
    $toolDir = Join-Path $InstallDir $plat.expectedSubdir
    $toolMarker = Join-Path $toolDir $plat.verifyFile
    Write-Host "==> $name $($tool.version)" -ForegroundColor Yellow

    if (Test-Path $toolMarker) {
        Write-Host "  [OK] Found $toolMarker" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] $name $($tool.version) not found in $toolDir" -ForegroundColor Red
        $Failures++
    } else {
        Ensure-Dir $DownloadsDir
        Ensure-Dir $toolDir
        $archivePath = Join-Path $DownloadsDir $plat.archiveName
        if (-not (Test-Path $archivePath)) {
            Write-Host "  [DOWNLOAD] $($plat.url)"
            Save-Download -Uri $plat.url -OutFile $archivePath
        }
        Test-Checksum -FilePath $archivePath -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        # The tar of Windows. Another one takes the letter of the drive for a computer.
        & "$env:SystemRoot\System32\tar.exe" -xzf $archivePath -C $toolDir
        if (-not (Test-Path $toolMarker)) { throw "The archive has no $($plat.verifyFile)" }
        Write-Host "  [OK] $name $($tool.version) ready in $toolDir" -ForegroundColor Green
    }
}

# --- Renode ---
if ($Selected -contains "renode") {
    $renode = $Manifest.tools.renode
    $plat = $renode.platforms."windows-x64"
    $renodeDir = Join-Path $InstallDir $plat.expectedSubdir
    $renodeExe = Join-Path $renodeDir $plat.verifyFile
    Write-Host "==> Renode $($renode.version) (out-of-process)" -ForegroundColor Yellow

    if (Test-Path $renodeExe) {
        Write-Host "  [OK] Found $renodeExe" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] Renode $($renode.version) not found in $renodeDir" -ForegroundColor Red
        $Failures++
    } else {
        Ensure-Dir $DownloadsDir
        Ensure-Dir $renodeDir
        $archivePath = Join-Path $DownloadsDir $plat.archiveName
        if (-not (Test-Path $archivePath)) {
            Write-Host "  [DOWNLOAD] $($plat.url)"
            Save-Download -Uri $plat.url -OutFile $archivePath
        }
        Test-Checksum -FilePath $archivePath -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        Expand-Archive -Path $archivePath -DestinationPath $renodeDir -Force
        if (-not (Test-Path $renodeExe)) { throw "Renode has no $($plat.verifyFile)" }
        Write-Host "  [OK] Renode $($renode.version) ready in $renodeDir" -ForegroundColor Green
    }
}

# --- KiCad ---
if ($Selected -contains "kicad") {
    $kicad = $Manifest.tools.kicad
    $plat = $kicad.platforms."windows-x64"
    $kicadDir = Join-Path $InstallDir $plat.expectedSubdir
    $kicadMarker = Join-Path $kicadDir $plat.verifyFile
    Write-Host "==> KiCad $($kicad.version)" -ForegroundColor Yellow

    if (Test-Path $kicadMarker) {
        Write-Host "  [OK] Found $kicadMarker" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] KiCad $($kicad.version) not found in $kicadDir" -ForegroundColor Red
        $Failures++
    } elseif (-not (Get-Command 7z -ErrorAction SilentlyContinue)) {
        throw "7z was not found. Install 7-Zip and add its folder to PATH, to unpack KiCad"
    } else {
        Ensure-Dir $DownloadsDir
        Ensure-Dir $kicadDir
        $archivePath = Join-Path $DownloadsDir $plat.archiveName
        if (-not (Test-Path $archivePath)) {
            Write-Host "  [DOWNLOAD] $($plat.url)"
            $ProgressPreference = "SilentlyContinue" # Drawing it slows the download down.
            Save-Download -Uri $plat.url -OutFile $archivePath
        }
        Test-Checksum -FilePath $archivePath -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        # Only unpacks it. The setup of KiCad does not run.
        & 7z x -y "-o$kicadDir" '-x!$PLUGINSDIR' '-x!uninstaller.exe' $archivePath | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "7z failed with exit code $LASTEXITCODE" }
        if (-not (Test-Path $kicadMarker)) { throw "The archive has no $($plat.verifyFile)" }
        Write-Host "  [OK] KiCad $($kicad.version) ready in $kicadDir" -ForegroundColor Green
    }
}

# --- Libraries for KiCad ---
if ($Selected -contains "kicad-libraries") {
    Write-Host "==> Libraries of other makers for KiCad" -ForegroundColor Yellow
    $script = Join-Path $PSScriptRoot "setup_kicad_libraries.py"
    if ($VerifyOnly) {
        & python $script $InstallDir --verify-only
        if ($LASTEXITCODE -ne 0) { $Failures++ }
    } else {
        & python $script $InstallDir
        if ($LASTEXITCODE -ne 0) { throw "The libraries for KiCad could not be set up" }
    }
}

# --- OpenFOAM ---
if ($Selected -contains "openfoam") {
    $of = $Manifest.tools.openfoam
    $plat = $of.platforms."windows-x64"
    $ofDir = Join-Path $InstallDir $plat.expectedSubdir
    $ofExe = Get-ChildItem -Path $ofDir -Recurse -Filter $plat.verifyExe -ErrorAction SilentlyContinue | Select-Object -First 1
    $ofOnPath = Get-Command simpleFoam -ErrorAction SilentlyContinue
    Write-Host "==> OpenFOAM $($of.version) (out-of-process)" -ForegroundColor Yellow

    if ($ofExe) {
        Write-Host "  [OK] Found $($ofExe.FullName)" -ForegroundColor Green
    } elseif ($ofOnPath) {
        Write-Host "  [OK] Found on PATH: $($ofOnPath.Source)" -ForegroundColor Green
    } elseif ($VerifyOnly) {
        Write-Host "  [MISSING] OpenFOAM $($of.version) not found in $ofDir or PATH" -ForegroundColor Red
        $Failures++
    } else {
        $user = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
        if ($user.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
            throw "Run this script without administrator rights. With them, the OpenFOAM installer also installs Microsoft MPI."
        }
        Ensure-Dir $DownloadsDir
        $installerPath = Join-Path $DownloadsDir $plat.archiveName
        if (-not (Test-Path $installerPath)) {
            Write-Host "  [DOWNLOAD] $($plat.url)"
            Save-Download -Uri $plat.url -OutFile $installerPath
        }
        Test-Checksum -FilePath $installerPath -Algorithm $plat.checksum.algorithm -Expected $plat.checksum.value
        Write-Host "  [INSTALL] $installerPath -> $ofDir (about 1.1 GB, takes a few minutes)"
        Ensure-Dir (Split-Path -Parent $ofDir)
        # The installer takes everything after /D= as the folder. It must come last, without quotes.
        $target = [IO.Path]::GetFullPath($ofDir)
        $install = Start-Process -FilePath $installerPath -ArgumentList "/S /D=$target" -Wait -PassThru
        if ($install.ExitCode -ne 0) { throw "The OpenFOAM installer failed with exit code $($install.ExitCode)" }
        $ofExe = Get-ChildItem -Path $ofDir -Recurse -Filter $plat.verifyExe -ErrorAction SilentlyContinue | Select-Object -First 1
        if (-not $ofExe) { throw "OpenFOAM has no $($plat.verifyExe) in $ofDir" }
        Write-Host "  [OK] OpenFOAM $($of.version) ready in $ofDir" -ForegroundColor Green
    }

    # The programs do not start without Microsoft MPI, unless they use the library for one core that
    # comes with them.
    if ($ofExe -and -not $VerifyOnly -and -not (Test-Path (Join-Path $env:SystemRoot "System32/msmpi.dll"))) {
        $platformDir = Split-Path -Parent (Split-Path -Parent $ofExe.FullName)
        $single = Get-ChildItem -Path $platformDir -Recurse -Filter "libPstream.dll-dummy" | Select-Object -First 1
        if (-not $single) { throw "OpenFOAM has no libPstream.dll-dummy in $platformDir" }
        Copy-Item -Path $single.FullName -Destination (Join-Path $single.DirectoryName "libPstream.dll") -Force
        Write-Host "  [OK] Microsoft MPI is not installed, so OpenFOAM is set to one core" -ForegroundColor Green
    }
}

Write-Host ""
if ($VerifyOnly -and $Failures -gt 0) {
    Write-Host "Verification completed with $Failures missing tool(s)." -ForegroundColor Red
    exit 1
}
if ($Failures -gt 0) {
    Write-Host "Setup finished with $Failures manual step(s) remaining." -ForegroundColor DarkYellow
    exit 0
}
Write-Host "All selected external tools verified/configured." -ForegroundColor Green
