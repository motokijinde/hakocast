using System.IO;

namespace HakoCastServerWin.Services;

public static class FFmpegLocator
{
    /// <summary>アプリに同梱されたものを優先し、なければ開発用パス・PATH から探す。</summary>
    public static string? Find(string name)
    {
        var exe = name.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) ? name : name + ".exe";
        var baseDir = AppContext.BaseDirectory;
        var candidates = new List<string>
        {
            Path.Combine(baseDir, "ffmpeg", exe),
            Path.Combine(baseDir, exe),
        };

        var pathEnv = Environment.GetEnvironmentVariable("PATH");
        if (!string.IsNullOrEmpty(pathEnv))
        {
            foreach (var dir in pathEnv.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
            {
                candidates.Add(Path.Combine(dir.Trim(), exe));
            }
        }

        return candidates.FirstOrDefault(File.Exists);
    }
}
