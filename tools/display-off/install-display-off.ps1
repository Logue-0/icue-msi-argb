# Registers icue-display-off.exe to start at logon (Task Scheduler) and starts it now.
# Usage: .\install-display-off.ps1 [-Uninstall]   (asks for admin)
param([switch]$Uninstall, [string]$User)
$me = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
if (-not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
  $user = "$env:USERDOMAIN\$env:USERNAME"
  $a = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -User `"$user`""; if ($Uninstall) { $a += ' -Uninstall' }
  Start-Process powershell -Verb RunAs -ArgumentList $a -Wait; exit }
$exe  = Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'bin\icue-display-off.exe'
$name = 'iCUE display off'
$logf = Join-Path $PSScriptRoot 'install-display-off.log'
function Say($s) { Add-Content -Path $logf -Value ("{0:yyyy-MM-dd HH:mm:ss} {1}" -f (Get-Date), $s) }
try {
  Unregister-ScheduledTask -TaskName $name -Confirm:$false -ErrorAction SilentlyContinue
  Get-Process icue-display-off -ErrorAction SilentlyContinue | Stop-Process -Force
  if ($Uninstall) { Say 'removed'; exit }
  if (-not (Test-Path $exe)) { throw "missing $exe" }
  $act = New-ScheduledTaskAction -Execute $exe
  $trg = New-ScheduledTaskTrigger -AtLogOn -User $User
  $pri = New-ScheduledTaskPrincipal -UserId $User -LogonType Interactive -RunLevel Limited
  $set = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit 0 -MultipleInstances IgnoreNew
  Register-ScheduledTask -TaskName $name -Action $act -Trigger $trg -Principal $pri -Settings $set -Force | Out-Null
  Start-ScheduledTask -TaskName $name
  Say "installed for $User -> $exe"
} catch { Say "ERROR: $($_.Exception.Message)" }
