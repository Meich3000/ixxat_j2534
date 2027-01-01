# Registriert ixxat_j2534.dll als J2534-Geraet "IXXAT simplyCAN" (PassThruSupport.04.04, 32-Bit-Sicht).
# Als Administrator ausfuehren.   Entfernen:  register.ps1 -Remove
param([switch]$Remove)
$ErrorActionPreference = 'Stop'

$name = 'IXXAT simplyCAN'                       # Registry-Schluessel = Anzeigename in ODIS
$dll  = Join-Path $PSScriptRoot 'ixxat_j2534.dll'
$root = 'HKLM:\SOFTWARE\WOW6432Node\PassThruSupport.04.04'
$path = Join-Path $root $name

$me = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Bitte als Administrator ausfuehren.' }

if ($Remove) {
  if (Test-Path $path) { Remove-Item $path -Recurse -Force; "entfernt: $path" } else { "nicht registriert: $path" }
  return
}

if (-not (Test-Path $dll)) { throw "ixxat_j2534.dll fehlt neben register.ps1 - erst src\build.bat ausfuehren." }
if (-not (Test-Path $root)) { New-Item $root -Force | Out-Null }
if (-not (Test-Path $path)) { New-Item $path | Out-Null }
New-ItemProperty $path -Name 'Name'            -Value $name      -PropertyType String -Force | Out-Null
New-ItemProperty $path -Name 'Vendor'          -Value 'Eigenbau' -PropertyType String -Force | Out-Null
New-ItemProperty $path -Name 'FunctionLibrary' -Value $dll       -PropertyType String -Force | Out-Null
New-ItemProperty $path -Name 'CAN'             -Value 1          -PropertyType DWord  -Force | Out-Null
"registriert: $path -> $dll"
