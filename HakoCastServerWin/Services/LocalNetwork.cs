using System.Net.NetworkInformation;
using System.Net.Sockets;

namespace HakoCastServerWin.Services;

public static class LocalNetwork
{
    /// <summary>iPhone から接続できる、この PC の IPv4 アドレス。</summary>
    public static string? Address()
    {
        var candidates = new List<(bool HasGateway, bool IsWifiOrEthernet, string Address)>();

        foreach (var nic in NetworkInterface.GetAllNetworkInterfaces())
        {
            if (nic.OperationalStatus != OperationalStatus.Up) continue;
            if (nic.NetworkInterfaceType is NetworkInterfaceType.Loopback or NetworkInterfaceType.Tunnel) continue;

            // VPN や仮想アダプタは iPhone から届かないため除外
            var desc = nic.Description.ToLowerInvariant();
            if (desc.Contains("vpn") || desc.Contains("virtual") || desc.Contains("hyper-v") ||
                desc.Contains("vmware") || desc.Contains("virtualbox") || desc.Contains("wintun") ||
                desc.Contains("tailscale") || desc.Contains("zerotier") || desc.Contains("wsl"))
            {
                continue;
            }

            var props = nic.GetIPProperties();
            bool hasGateway = props.GatewayAddresses.Any(g => g.Address.AddressFamily == AddressFamily.InterNetwork);
            bool isLan = nic.NetworkInterfaceType is NetworkInterfaceType.Wireless80211 or NetworkInterfaceType.Ethernet;

            foreach (var ua in props.UnicastAddresses)
            {
                if (ua.Address.AddressFamily != AddressFamily.InterNetwork) continue;
                var addr = ua.Address.ToString();
                if (addr.StartsWith("169.254.", StringComparison.Ordinal)) continue;
                candidates.Add((hasGateway, isLan, addr));
            }
        }

        return candidates
            .OrderByDescending(c => c.HasGateway)
            .ThenByDescending(c => c.IsWifiOrEthernet)
            .Select(c => c.Address)
            .FirstOrDefault();
    }
}
