<#
.SYNOPSIS
    Installs SPARK3D with its Windows installer, starts it, updates it and removes it again.
.DESCRIPTION
    Installs into the account that runs this script, so use a test computer. Without a graphics card,
    -OpenGLDir names a folder with Mesa's software OpenGL, which is only added for the test.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Setup,
    [Parameter(Mandatory)][string]$Package,
    [string]$OpenGLDir = ""
)

$ErrorActionPreference = "Stop"
$Setup = (Resolve-Path $Setup).Path
$Package = (Resolve-Path $Package).Path
$App = Join-Path $env:LOCALAPPDATA "Programs\SPARK3D"
$Exe = Join-Path $App "SPARK3D.exe"
$Menu = Join-Path ([Environment]::GetFolderPath("Programs")) "SPARK3D.lnk"
$Desktop = Join-Path ([Environment]::GetFolderPath("Desktop")) "SPARK3D.lnk"
$Entry = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SPARK3D"
$Classes = "HKCU:\Software\Classes"

function Assert-That {
    param([bool]$Condition, [string]$What)
    if (-not $Condition) { throw "Failed: $What" }
    Write-Host "  [OK] $What"
}

# Runs a program and returns its exit code. A window that waits for someone must not block the test.
function Invoke-Program {
    param([string]$Path, [string[]]$Arguments, [int]$Seconds = 300)
    $process = Start-Process -FilePath $Path -ArgumentList $Arguments -PassThru
    $null = $process.Handle # Without this, PowerShell forgets the exit code.
    if (-not $process.WaitForExit($Seconds * 1000)) {
        $process.Kill()
        throw "$(Split-Path -Leaf $Path) did not finish in $Seconds seconds"
    }
    return $process.ExitCode
}

function Wait-Until {
    param([scriptblock]$Condition, [int]$Seconds)
    for ($i = 0; $i -lt $Seconds * 2 -and -not (& $Condition); $i++) { Start-Sleep -Milliseconds 500 }
    return [bool](& $Condition)
}

if (Test-Path $Entry) { throw "SPARK3D is already installed here. This test would remove it." }
# The app must find its own files, not the ones of the build.
Remove-Item Env:QT_PLUGIN_PATH, Env:QML_IMPORT_PATH -ErrorAction SilentlyContinue

Write-Host "==> Install"
Assert-That ((Invoke-Program $Setup "/S") -eq 0) "the setup finishes"
$files = Get-ChildItem $Package -Recurse -File
$wrong = @($files | Where-Object {
    $copy = Join-Path $App $_.FullName.Substring($Package.Length + 1)
    -not (Test-Path -LiteralPath $copy) -or (Get-Item -LiteralPath $copy).Length -ne $_.Length
})
Assert-That ($files.Count -gt 0 -and $wrong.Count -eq 0) "all $($files.Count) files are installed"
Assert-That ((Test-Path $Menu) -and (Test-Path $Desktop)) "there are shortcuts in the Start menu and on the desktop"
Assert-That ((Get-ItemProperty $Entry).InstallLocation -eq $App) "Windows lists the app for uninstalling"

Write-Host "==> Start"
$openGL = @()
if ($OpenGLDir) {
    foreach ($name in "opengl32.dll", "libgallium_wgl.dll") {
        Copy-Item (Join-Path $OpenGLDir $name) $App
        $openGL += Join-Path $App $name
    }
}
$part = Join-Path $App "designs\openframe-5f\Top.step"
Assert-That ((Invoke-Program $Exe @("--self-test", "`"$part`"") 120) -eq 0) "the installed app starts and opens a file"

Write-Host "==> Open a document with a double-click"
$document = Join-Path ([IO.Path]::GetTempPath()) "not really a part.spark3d"
Set-Content -LiteralPath $document "test"
Start-Process -FilePath $document
$isOpen = { @(Get-Process SPARK3D -ErrorAction SilentlyContinue | Where-Object Path -eq $Exe).Count -gt 0 }
Assert-That (Wait-Until $isOpen 60) "a double-click on a .spark3d file starts SPARK3D"
Assert-That ((Invoke-Program $Setup "/S") -eq 2) "the setup changes nothing while SPARK3D is open"
Get-Process SPARK3D | Where-Object Path -eq $Exe | Stop-Process -Force
Assert-That (Wait-Until { -not (& $isOpen) } 30) "SPARK3D is closed again"
Remove-Item -LiteralPath $document

Assert-That ((Get-ItemProperty "$Classes\.spark3dshow")."(default)" -eq "SPARK3D.Presentation") "presentations open with SPARK3D too"
Assert-That ((Get-ItemProperty "$Classes\.spark3ddraw")."(default)" -eq "SPARK3D.Drawing") "drawings open with SPARK3D too"

Write-Host "==> Update"
$openGL | Remove-Item
$own = Join-Path $App "my own part.spark3d"
Set-Content -LiteralPath $own "mine"
Remove-Item $Desktop
Assert-That ((Invoke-Program $Setup "/S") -eq 0) "the setup updates an installed version"
Assert-That ((Test-Path $Exe) -and (Test-Path -LiteralPath $own)) "the update keeps files of the user"
Assert-That (-not (Test-Path $Desktop)) "the update does not bring back a deleted desktop shortcut"

Write-Host "==> Uninstall"
$null = Invoke-Program (Join-Path $App "Uninstall.exe") "/S"
# The uninstaller goes on in a copy of itself, because a running program cannot be deleted.
Assert-That (Wait-Until { -not (Test-Path $Entry) } 120) "the app is no longer listed in Windows"
$left = @(Get-ChildItem $App -Recurse -Force | ForEach-Object Name)
Assert-That ($left.Count -eq 1 -and $left[0] -eq "my own part.spark3d") "only the file of the user is left (found: $left)"
Assert-That (-not (Test-Path $Menu)) "the Start menu entry is gone"
Assert-That (-not (Test-Path "$Classes\.spark3d") -and -not (Test-Path "$Classes\SPARK3D.Document")) "the file type is gone"
Assert-That (-not (Test-Path "$Classes\.spark3dshow") -and -not (Test-Path "$Classes\SPARK3D.Presentation")) "the file type of presentations is gone"
Assert-That (-not (Test-Path "$Classes\.spark3ddraw") -and -not (Test-Path "$Classes\SPARK3D.Drawing")) "the file type of drawings is gone"
Remove-Item $App -Recurse
Write-Host "The installer works."
