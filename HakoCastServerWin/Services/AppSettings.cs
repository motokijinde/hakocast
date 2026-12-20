using System.IO;
using System.Text.Json;

namespace HakoCastServerWin.Services;

/// <summary>アプリ設定の保存。Mac 版の UserDefaults に相当する。</summary>
public sealed class AppSettings
{
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

    public bool PreventsSleep { get; set; } = true;
    public bool Serving { get; set; } = false;  // 前回終了時に配信していたか。初回は OFF から始める
    public int Port { get; set; } = 0;

    public static string AppDataDirectory =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "HakoCast Server");

    private static string SettingsPath => Path.Combine(AppDataDirectory, "settings.json");

    public static AppSettings Load()
    {
        try
        {
            if (File.Exists(SettingsPath))
            {
                var json = File.ReadAllText(SettingsPath);
                return JsonSerializer.Deserialize<AppSettings>(json) ?? new AppSettings();
            }
        }
        catch
        {
        }
        return new AppSettings();
    }

    public void Save()
    {
        try
        {
            Directory.CreateDirectory(AppDataDirectory);
            File.WriteAllText(SettingsPath, JsonSerializer.Serialize(this, JsonOptions));
        }
        catch
        {
        }
    }
}
