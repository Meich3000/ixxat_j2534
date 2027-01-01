# Startet den echten VW-Layer kurz mit dem registrierten "IXXAT simplyCAN" und beendet ihn wieder.
# Voraussetzung: register.ps1 ist gelaufen, simplyCAN steckt, ODIS ist geschlossen. Keine Adminrechte noetig.
param([string]$Layer = 'C:\Program Files\VW_PDUAPI_OE\PduProtocolLayer.J2534.exe')
if (Get-Process 'PduProtocolLayer.J2534' -ErrorAction SilentlyContinue) { throw 'Ein VW-Layer laeuft bereits - ODIS zuerst schliessen.' }
$p = Start-Process $Layer -ArgumentList '"IXXAT simplyCAN"' -PassThru -WindowStyle Hidden
$null = $p.Handle
if ($p.WaitForExit(3000)) { "FEHLER: Layer beendet, ExitCode $($p.ExitCode) (4 = DLL nicht geladen oder PassThruOpen fehlgeschlagen)"; exit 1 }
$ports = (Get-NetTCPConnection -OwningProcess $p.Id -State Listen -ErrorAction SilentlyContinue | ForEach-Object { "$($_.LocalAddress):$($_.LocalPort)" }) -join ', '
Stop-Process -Id $p.Id
"OK: Layer hat die DLL geladen, PassThruOpen war erfolgreich, lauscht auf $ports"
