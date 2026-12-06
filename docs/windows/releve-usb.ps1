# Windows PowerShell 5.1 ou PowerShell 7 sur Windows
# Aucun changement de pilote ou de configuration. Le relevé omet les numéros de série.
$ErrorActionPreference = 'Stop'

function Get-UsbDevices {
    Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match '^(USB|USBPRINT)\\' }
}

$null = Read-Host "Débranchez la U8 puis appuyez sur Entrée pour relever l'état initial"
$before = @(Get-UsbDevices | Select-Object -ExpandProperty InstanceId)
$null = Read-Host "Allumez et branchez uniquement la U8 par USB. Une fois Windows prêt, appuyez sur Entrée"
$after = @(Get-UsbDevices | Where-Object { $_.InstanceId -notin $before })

if ($after.Count -eq 0) {
    Write-Output "Aucun nouveau périphérique USB détecté. Vérifiez le câble de données et le port, puis recommencez."
    return
}

foreach ($device in $after) {
    $property = Get-PnpDeviceProperty -InstanceId $device.InstanceId -KeyName 'DEVPKEY_Device_HardwareIds' -ErrorAction SilentlyContinue
    $driver = Get-PnpDeviceProperty -InstanceId $device.InstanceId -KeyName 'DEVPKEY_Device_DriverInfPath' -ErrorAction SilentlyContinue
    [pscustomobject]@{
        Nom = $device.FriendlyName
        Classe = $device.Class
        Etat = $device.Status
        IdentifiantsMateriels = (@($property.Data) -join ', ')
        PiloteINF = $driver.Data
    } | Format-List
}
