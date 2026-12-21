using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Windows;
using HakoCastServerWin.Bridge;
using HakoCastServerWin.Services;
using Microsoft.Win32;

namespace HakoCastServerWin.ViewModels;

/// <summary>Mac 版 MenuBarViewModel.swift と 1:1 で対応する状態管理クラス。</summary>
public sealed class TrayViewModel
{
    private readonly CoreEngineBridge _core = new();
    private readonly SleepPreventer _sleepPreventer = new();
    private readonly AppSettings _settings = AppSettings.Load();

    public CoreStatus? Status { get; private set; }
    public string? StartupError { get; private set; }
    public string? ServingError { get; private set; }
    public bool IsBusy { get; private set; }
    public bool LaunchAtLogin { get; private set; } = LaunchAtLoginManager.IsEnabled;

    public bool PreventsSleep
    {
        get => _settings.PreventsSleep;
        set
        {
            if (_settings.PreventsSleep == value) return;
            _settings.PreventsSleep = value;
            _settings.Save();
            UpdateSleepPrevention();
            NotifyChanged();
        }
    }

    public bool IsServing => Status?.Serving ?? false;

    public static string Version =>
        Assembly.GetExecutingAssembly().GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion
            ?.Split('+')[0]
        ?? "0.1";

    public static string Copyright =>
        Assembly.GetExecutingAssembly().GetCustomAttribute<AssemblyCopyrightAttribute>()?.Copyright
        ?? "Copyright © 2026 JINDE";

    public event Action? StateChanged;

    public async Task InitializeAsync(string[] args)
    {
        var ffmpeg = FFmpegLocator.Find("ffmpeg");
        var ffprobe = FFmpegLocator.Find("ffprobe");
        if (ffmpeg is null || ffprobe is null)
        {
            StartupError = "ffmpeg が見つかりません";
            NotifyChanged();
            return;
        }

        var data = Path.Combine(AppSettings.AppDataDirectory, "data");
        var cache = Path.Combine(AppSettings.AppDataDirectory, "cache");
#if DEBUG
        // 起動引数 `-testDirectory <パス>` で、普段のデータに触れずに動作確認できる
        for (int i = 0; i + 1 < args.Length; i++)
        {
            if (args[i] == "-testDirectory")
            {
                data = Path.Combine(args[i + 1], "data");
                cache = Path.Combine(args[i + 1], "cache");
                break;
            }
        }
#endif
        try
        {
            await _core.OpenAsync(data, cache, ffmpeg, ffprobe);
        }
        catch (Exception ex)
        {
            var current = Process.GetCurrentProcess();
            if (Process.GetProcessesByName(current.ProcessName).Length > 1)
            {
                QuitAsDuplicate();
                return;
            }
            StartupError = ex.Message;
            NotifyChanged();
            return;
        }

        if (_settings.Serving)
        {
            try
            {
                await StartServingAsync();
            }
            catch (Exception ex)
            {
                ServingError = ex.Message;
            }
        }

        await RefreshAsync();
    }

    private static void QuitAsDuplicate()
    {
        System.Windows.MessageBox.Show(
            "タスクトレイの箱のアイコンから操作できます。",
            "HakoCast Server はすでに起動しています",
            MessageBoxButton.OK,
            MessageBoxImage.Information);
        Environment.Exit(0);
    }

    public Task ShutdownAsync()
    {
        // スリープの設定はスレッドごとに記録されるため、UI スレッドにいるうちに解除する
        _sleepPreventer.Set(false);
        return _core.CloseAsync();
    }

    public async Task RefreshAsync()
    {
        UpdateLaunchAtLogin();
        try
        {
            var s = await _core.StatusAsync();
            if (!s.ValueEquals(Status)) Status = s;
        }
        catch
        {
        }
        UpdateSleepPrevention();
        NotifyChanged();
    }

    public void SetServing(bool on)
    {
        if (!on && !ConfirmsStop("配信をオフにしますか？", "オフにする")) return;
        ServingError = null;
        Perform(async () =>
        {
            if (on) await StartServingAsync();
            else await _core.StopAsync();
            _settings.Serving = on;
            _settings.Save();
        });
    }

    private async Task StartServingAsync()
    {
        int port = _settings.Port > 0 ? _settings.Port : 8777;
        // ペアリング済みの端末がつながりやすいよう、毎回同じポートを使う
        _settings.Port = await _core.StartAsync(port);
        _settings.Save();
    }

    public void ChooseFolders(Window? owner = null)
    {
        var dialog = new OpenFolderDialog
        {
            Title = "動画が入っているフォルダーを選んでください",
            Multiselect = true,
        };
        bool? ok = owner is not null ? dialog.ShowDialog(owner) : dialog.ShowDialog();
        if (ok == true && dialog.FolderNames.Length > 0)
        {
            AddFolders(dialog.FolderNames);
        }
    }

    public void AddFolders(IEnumerable<string> paths)
    {
        var list = paths.ToList();
        Perform(async () =>
        {
            var errors = new List<string>();
            foreach (var path in list)
            {
                try
                {
                    await _core.AddFolderAsync(path);
                }
                catch (Exception ex)
                {
                    var name = Path.GetFileName(path.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
                    if (string.IsNullOrEmpty(name)) name = path;
                    errors.Add($"「{name}」：{ex.Message}");
                }
            }
            if (errors.Count > 0) throw new CoreException(string.Join("\n", errors));
        });
    }

    public void RemoveFolder(long id) => Perform(() => _core.RemoveFolderAsync(id));
    public void Rescan() => Perform(() => _core.RescanAllAsync());
    public void RotateToken() => Perform(() => _core.RotateTokenAsync());

    public void SetLaunchAtLogin(bool on)
    {
        try
        {
            LaunchAtLoginManager.Set(on);
        }
        catch (Exception ex)
        {
            ShowError($"自動起動を変更できませんでした。\n{ex.Message}");
        }
        UpdateLaunchAtLogin();
        NotifyChanged();
    }

    /// <summary>TV 向けの番号を表示し直す。失敗したら null。</summary>
    public async Task<string?> OpenTvPairingAsync()
    {
        string? code = null;
        try
        {
            code = await _core.OpenPairingAsync();
        }
        catch
        {
        }
        await RefreshAsync();
        return code;
    }

    public async Task CloseTvPairingAsync()
    {
        try
        {
            await _core.ClosePairingAsync();
        }
        catch
        {
        }
        await RefreshAsync();
    }

    public string? PairingUrl(string host)
    {
        if (Status is not { Serving: true } s) return null;
        return QrCodeGenerator.PairingUrl(s.ServerId, host, s.Port, s.Token);
    }

    public bool ConfirmsStop(string question, string actionLabel)
    {
        int n = Status?.ActiveSessions ?? 0;
        if (n <= 0) return true;
        var result = System.Windows.MessageBox.Show(
            $"{n}台で視聴中です。{question}\n\n再生中の動画も止まります。（「はい」で{actionLabel}）",
            "HakoCast Server",
            MessageBoxButton.YesNo,
            MessageBoxImage.Warning,
            MessageBoxResult.No);
        return result == MessageBoxResult.Yes;
    }

    private void UpdateLaunchAtLogin() => LaunchAtLogin = LaunchAtLoginManager.IsEnabled;
    private void UpdateSleepPrevention() => _sleepPreventer.Set(PreventsSleep && IsServing);

    private async void Perform(Func<Task> action)
    {
        IsBusy = true;
        NotifyChanged();
        Exception? failure = null;
        try
        {
            await action();
        }
        catch (Exception ex)
        {
            failure = ex;
        }
        await RefreshAsync();
        IsBusy = false;
        NotifyChanged();
        if (failure is not null) ShowError(failure.Message);
    }

    private static void ShowError(string message)
    {
        System.Windows.MessageBox.Show(
            message,
            "操作を完了できませんでした",
            MessageBoxButton.OK,
            MessageBoxImage.Warning);
    }

    private void NotifyChanged() => StateChanged?.Invoke();
}
