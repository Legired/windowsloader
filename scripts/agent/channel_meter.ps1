# windowsloader - runs Windows arcade games with emulated cabinet hardware
# Copyright (C) 2026 Benjamin Maurin - njz3
# License: GNU General Public License version 3 (GPL v3)
#
# Each active output device's left and right peaks (Core Audio's IAudioMeterInformation), every
# 50 ms for -Seconds, written to -Out as CSV (t, device, left, right): a game's stereo checked.
#
#     powershell -NoProfile -ExecutionPolicy Bypass -File channel_meter.ps1 -Seconds 20 -Out meter.csv
param([int]$Seconds = 20, [string]$Out = "meter.csv")
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
[Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IMMDeviceEnumerator {
    [PreserveSig] int EnumAudioEndpoints(int dataFlow, int stateMask, out IMMDeviceCollection devices);
    [PreserveSig] int GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice ppDevice);
}
[Guid("0BD7A1BE-7A1A-44DB-8397-CC5392387B5E"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IMMDeviceCollection {
    [PreserveSig] int GetCount(out int n);
    [PreserveSig] int Item(int i, out IMMDevice d);
}
[Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IMMDevice {
    [PreserveSig] int Activate(ref Guid iid, int dwClsCtx, IntPtr pActivationParams, [MarshalAs(UnmanagedType.IUnknown)] out object ppInterface);
}
[Guid("C02216F6-8C67-4B5B-9D00-D008E73E0064"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IAudioMeterInformation {
    [PreserveSig] int GetPeakValue(out float pfPeak);
    [PreserveSig] int GetMeteringChannelCount(out int pnChannelCount);
    [PreserveSig] int GetChannelsPeakValues(int u32ChannelCount, [In, Out, MarshalAs(UnmanagedType.LPArray)] float[] afPeakValues);
}
[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] public class MMDeviceEnumeratorCom {}
public static class Meter {
    public static string Sample(int seconds) {
        var e = (IMMDeviceEnumerator)(new MMDeviceEnumeratorCom());
        IMMDeviceCollection c; e.EnumAudioEndpoints(0, 1, out c);
        int count; c.GetCount(out count);
        var sb0 = new System.Text.StringBuilder();
        var meters = new IAudioMeterInformation[count];
        for (int i = 0; i < count; i++) {
            IMMDevice d; c.Item(i, out d);
            Guid g = typeof(IAudioMeterInformation).GUID; object o;
            d.Activate(ref g, 23, IntPtr.Zero, out o);
            meters[i] = (IAudioMeterInformation)o;
        }
        var sb = new System.Text.StringBuilder("t,dev,l,r" + (char)10);
        var sw = System.Diagnostics.Stopwatch.StartNew();
        while (sw.Elapsed.TotalSeconds < seconds) {
            for (int i = 0; i < count; i++) {
                int n; meters[i].GetMeteringChannelCount(out n);
                var p = new float[Math.Max(n, 2)];
                meters[i].GetChannelsPeakValues(n, p);
                sb.AppendFormat(System.Globalization.CultureInfo.InvariantCulture, "{0:F2},{1},{2:F3},{3:F3}" + (char)10, sw.Elapsed.TotalSeconds, i, p[0], p[1]);
            }
            System.Threading.Thread.Sleep(50);
        }
        return sb.ToString();
    }
}
"@
[Meter]::Sample($Seconds) | Set-Content $Out
