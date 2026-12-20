using System.IO;
using System.Windows.Media.Imaging;
using QRCoder;

namespace HakoCastServerWin.Services;

public static class QrCodeGenerator
{
    public static string PairingUrl(string serverId, string host, int port, string token) =>
        $"hakocast://pair?id={Uri.EscapeDataString(serverId)}&host={Uri.EscapeDataString(host)}&port={port}&token={Uri.EscapeDataString(token)}";

    public static BitmapImage? Image(string text)
    {
        using var generator = new QRCodeGenerator();
        using var data = generator.CreateQrCode(text, QRCodeGenerator.ECCLevel.M);
        using var pngQr = new PngByteQRCode(data);
        var bytes = pngQr.GetGraphic(8);

        var image = new BitmapImage();
        using (var ms = new MemoryStream(bytes))
        {
            image.BeginInit();
            image.CacheOption = BitmapCacheOption.OnLoad;
            image.StreamSource = ms;
            image.EndInit();
        }
        image.Freeze();
        return image;
    }
}
