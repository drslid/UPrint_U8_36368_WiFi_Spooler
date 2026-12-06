<#
.SYNOPSIS
Observe les annonces IPP UPrint U8 et les imprimantes IPP reconnues par Windows.
.EXAMPLE
powershell.exe -NoProfile -File .\tools\test_windows_discovery.ps1 -Seconds 15
.DESCRIPTION
Lecture seule, sans Bonjour, pilote, association ni envoi de document.
Utiliser Windows PowerShell 5.1 et le meme reseau local que le C6.
Une absence pendant le delai indique seulement le resultat de cette observation.
#>
param([ValidateRange(2, 60)][int]$Seconds = 12)
$ErrorActionPreference = 'Stop'
if ($PSVersionTable.PSEdition -ne 'Desktop') {
    throw 'Lancez ce script avec powershell.exe (Windows PowerShell 5.1).'
}

# Windows PowerShell cannot subscribe to WinRT events directly. Compile a
# small watcher against the metadata and runtime shipped with Windows.
$params = New-Object System.CodeDom.Compiler.CompilerParameters
$params.GenerateInMemory = $true
$references = @('System.dll', 'System.Core.dll',
    "$env:windir\System32\WinMetadata\Windows.Devices.winmd",
    "$env:windir\System32\WinMetadata\Windows.Foundation.winmd")
foreach ($name in 'System.Runtime','System.Runtime.WindowsRuntime','System.Collections',
                  'System.Threading.Tasks','System.Runtime.InteropServices.WindowsRuntime') {
    $references += [Reflection.Assembly]::LoadWithPartialName($name).Location
}
$params.ReferencedAssemblies.AddRange([string[]]$references)
$source = @'
using System;
using System.Collections.Generic;
using System.Threading;
using Windows.Devices.Enumeration;
public class U8WindowsDiscovery {
    public static void Run(int seconds) {
        var records = new SortedSet<string>();
        var watchers = new List<DeviceWatcher>();
        string[] labels = { "Service DNS-SD", "Imprimante Windows DAFIPP" };
        string[] queries = {
            "System.Devices.AepService.ProtocolId:=\"{4526e8c1-8aac-4153-9b16-55e86ada0e54}\" " +
            "AND System.Devices.Dnssd.Domain:=\"local\" AND System.Devices.Dnssd.ServiceName:=\"_ipp._tcp\"",
            "System.Devices.Aep.ProtocolId:=\"{9f73fafd-2343-4bf9-a532-ad20e2674bea}\""
        };
        string[] properties = { "System.Devices.Dnssd.TextAttributes" };
        bool[] found = new bool[2];
        try {
            for (int i = 0; i < queries.Length; i++) {
                int index = i;
                var kind = i == 0 ? DeviceInformationKind.AssociationEndpointService : DeviceInformationKind.AssociationEndpoint;
                DeviceWatcher w = DeviceInformation.CreateWatcher(queries[i], properties, kind);
                w.Added += (sender, device) => {
                    if (device.Name.IndexOf("UPrint U8", StringComparison.OrdinalIgnoreCase) < 0 &&
                        device.Id.IndexOf("uprint-u8", StringComparison.OrdinalIgnoreCase) < 0) return;
                    lock (records) {
                        found[index] = true;
                        records.Add(labels[index] + " : " + device.Name);
                        object txt;
                        if (device.Properties.TryGetValue(properties[0], out txt) && txt is string[]) {
                            foreach (string field in (string[])txt) {
                                string key = field.Split('=')[0].ToLowerInvariant();
                                if (key == "pdl" || key == "urf" || key == "rp" || key == "adminurl" || key == "product")
                                    records.Add("  TXT " + field);
                            }
                        }
                    }
                };
                // WinRT requires all three subscriptions for live device notifications.
                w.Updated += (sender, update) => {};
                w.Removed += (sender, removed) => {};
                w.Start();
                watchers.Add(w);
            }
            Thread.Sleep(TimeSpan.FromSeconds(seconds));
            lock (records) {
                foreach (string record in records) Console.WriteLine(record);
                for (int i = 0; i < watchers.Count; i++) {
                    if (watchers[i].Status == DeviceWatcherStatus.Aborted)
                        throw new Exception("Le fournisseur Windows a interrompu la recherche : " + labels[i]);
                    if (!found[i]) Console.WriteLine("{0} : aucune U8 observee en {1} s", labels[i], seconds);
                }
            }
        } finally {
            foreach (DeviceWatcher w in watchers) {
                if (w.Status == DeviceWatcherStatus.Started || w.Status == DeviceWatcherStatus.EnumerationCompleted) w.Stop();
            }
        }
    }
}
'@
$compiler = New-Object Microsoft.CSharp.CSharpCodeProvider
try {
    $build = $compiler.CompileAssemblyFromSource($params, $source)
    if ($build.Errors.HasErrors) { throw ($build.Errors -join [Environment]::NewLine) }
    $build.CompiledAssembly.GetType('U8WindowsDiscovery').GetMethod('Run').Invoke($null, @($Seconds))
} finally {
    $compiler.Dispose()
}
