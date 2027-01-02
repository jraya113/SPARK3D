<#
.SYNOPSIS
    Installs Spark Designer or Spark Vault with its Windows installer, starts it, updates it and removes it again.
.DESCRIPTION
    Installs into the account that runs this script, so use a test computer. Without a graphics card,
    -OpenGLDir names a folder with Mesa's software OpenGL, which is only added for the test.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Setup,
    [Parameter(Mandatory)][string]$Package,
    [string]$OpenGLDir = "",
    [ValidateSet("Spark Designer", "Spark Vault")][string]$Product = "Spark Designer",
    [string]$OldSetup = "" # Of SPARK3D, as Spark Designer was called until v0.8.0-review.15
)

$ErrorActionPreference = "Stop"
$Setup = (Resolve-Path $Setup).Path
$Package = (Resolve-Path $Package).Path
$Program = $Product.Replace(" ", "") # Also the name of its process
$App = Join-Path $env:LOCALAPPDATA "Programs\$Product"
$Exe = Join-Path $App "$Program.exe"
$Menu = Join-Path ([Environment]::GetFolderPath("Programs")) "$Product.lnk"
$Desktop = Join-Path ([Environment]::GetFolderPath("Desktop")) "$Product.lnk"
$Entry = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\$Product"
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

if (Test-Path $Entry) { throw "$Product is already installed here. This test would remove it." }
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
if ($Product -eq "Spark Designer") {
    $part = Join-Path $App "designs\openframe-5f\Top.step"
    Assert-That ((Invoke-Program $Exe @("--self-test", "`"$part`"") 120) -eq 0) "the installed app starts and opens a file"
} else {
    Assert-That ((Invoke-Program $Exe "--self-test" 120) -eq 0) "the installed app starts"
    Assert-That (Test-Path (Join-Path $App "spark3d-pdm-server.exe")) "the server for a vault on this computer is there"
}

Write-Host "==> Set up while the app is open"
$document = Join-Path ([IO.Path]::GetTempPath()) "not really a part.SPARK"
Set-Content -LiteralPath $document "test"
# A double-click on a document of Spark Designer starts it. Spark Vault has no documents.
if ($Product -eq "Spark Designer") { Start-Process -FilePath $document } else { Start-Process -FilePath $Exe }
$isOpen = { @(Get-Process $Program -ErrorAction SilentlyContinue | Where-Object Path -eq $Exe).Count -gt 0 }
Assert-That (Wait-Until $isOpen 60) "$Product is open"
Assert-That ((Invoke-Program $Setup "/S") -eq 2) "the setup changes nothing while $Product is open"
Get-Process $Program | Where-Object Path -eq $Exe | Stop-Process -Force
Assert-That (Wait-Until { -not (& $isOpen) } 30) "$Product is closed again"
Remove-Item -LiteralPath $document

$types = [ordered]@{
    ".SPARK" = "SPARK3D.Document"
    # From older versions
    ".SPARKS" = "SPARK3D.Assembly"; ".SPARKD" = "SPARK3D.Drawing"; ".SPARKP" = "SPARK3D.Presentation"
    ".spark3d" = "SPARK3D.Document"; ".spark3ddraw" = "SPARK3D.Drawing"; ".spark3dshow" = "SPARK3D.Presentation"
}
if ($Product -ne "Spark Designer") { $types.Clear() } # Spark Vault takes no file types.
foreach ($type in $types.GetEnumerator()) {
    Assert-That ((Get-ItemProperty "$Classes\$($type.Key)")."(default)" -eq $type.Value) "$($type.Key) files open with Spark Designer"
}

Write-Host "==> Update"
$openGL | Remove-Item
$own = Join-Path $App "my own part.SPARK"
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
Assert-That ($left.Count -eq 1 -and $left[0] -eq "my own part.SPARK") "only the file of the user is left (found: $left)"
Assert-That (-not (Test-Path $Menu)) "the Start menu entry is gone"
foreach ($type in $types.GetEnumerator()) {
    Assert-That (-not (Test-Path "$Classes\$($type.Key)") -and -not (Test-Path "$Classes\$($type.Value)")) "the file type $($type.Key) is gone"
}
Remove-Item $App -Recurse

if ($OldSetup) {
    Write-Host "==> Replace SPARK3D"
    $oldApp = Join-Path $env:LOCALAPPDATA "Programs\SPARK3D"
    $oldEntry = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SPARK3D"
    Assert-That ((Invoke-Program (Resolve-Path $OldSetup).Path "/S") -eq 0) "SPARK3D is installed"
    Assert-That ((Invoke-Program $Setup "/S") -eq 0) "the setup replaces it"
    Assert-That ((Get-ItemProperty $Entry).InstallLocation -eq $oldApp) "it stays in its folder"
    Assert-That (-not (Test-Path $oldEntry) -and -not (Test-Path (Join-Path $oldApp "SPARK3D.exe"))) "SPARK3D is gone"
    foreach ($folder in "Programs", "Desktop") {
        $links = @(Get-ChildItem ([Environment]::GetFolderPath($folder)) -Filter "*.lnk" | Where-Object BaseName -in "SPARK3D", $Product)
        Assert-That ($links.Count -eq 1 -and $links[0].BaseName -eq $Product) "only the new shortcut is in $folder"
    }
    $null = Invoke-Program (Join-Path $oldApp "Uninstall.exe") "/S"
    Assert-That (Wait-Until { -not (Test-Path $Entry) } 120) "it is uninstalled again"
}
Write-Host "The installer works."
