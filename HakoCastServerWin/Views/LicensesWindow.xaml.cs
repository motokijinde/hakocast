using System.IO;
using System.Windows;
using System.Windows.Input;

namespace HakoCastServerWin.Views;

public partial class LicensesWindow : Window
{
    private sealed record LicenseItem(string Name, string LicenseType, string Text);

    public LicensesWindow()
    {
        InitializeComponent();
        var dir = Path.Combine(AppContext.BaseDirectory, "Licenses");
        var items = new List<LicenseItem>
        {
            new("FFmpeg", "LGPL 2.1+", ReadFile(Path.Combine(dir, "LICENSE.ffmpeg"))),
            new("dav1d", "BSD 2-Clause", ReadFile(Path.Combine(dir, "LICENSE.dav1d"))),
            new("zimg", "WTFPL", ReadFile(Path.Combine(dir, "LICENSE.zimg"))),
            new("libiconv", "LGPL 2.1+", ReadFile(Path.Combine(dir, "LICENSE.libiconv"))),
            new("zlib", "zlib License", ReadFile(Path.Combine(dir, "LICENSE.zlib"))),
            new("bzip2", "bzip2 License", ReadFile(Path.Combine(dir, "LICENSE.bzip2"))),
            new("cpp-httplib", "MIT", ReadFile(Path.Combine(dir, "LICENSE.httplib"))),
            new("JSON for Modern C++", "MIT", ReadFile(Path.Combine(dir, "LICENSE.json"))),
            new("SQLite", "Public Domain",
                "SQLite is in the Public Domain.\nhttps://www.sqlite.org/copyright.html"),
            new("QRCoder", "MIT", ReadFile(Path.Combine(dir, "LICENSE.qrcoder"))),
            new(".NET", "MIT", ReadFile(Path.Combine(dir, "LICENSE.dotnet")) + "\n" + ReadFile(Path.Combine(dir, "NOTICES.dotnet"))),
        };
        LicensesList.ItemsSource = items;
    }

    private static string ReadFile(string path)
    {
        try
        {
            return File.Exists(path) ? File.ReadAllText(path) : "";
        }
        catch
        {
            return "";
        }
    }

    private void Window_KeyDown(object sender, System.Windows.Input.KeyEventArgs e)
    {
        if (e.Key == Key.Escape) Close();
    }
}
