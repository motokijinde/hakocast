using System.Drawing;
using System.Drawing.Imaging;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Windows;
using HakoCastServerWin.ViewModels;
using HakoCastServerWin.Views;
using Forms = System.Windows.Forms;

namespace HakoCastServerWin;

public partial class App : System.Windows.Application
{
    private readonly TrayViewModel _model = new();
    private Forms.NotifyIcon? _trayIcon;
    private Forms.ContextMenuStrip? _menu;
    private Icon? _servingIcon;
    private Icon? _stoppedIcon;
    private FolderSettingsWindow? _folderWindow;
    private QrPairingWindow? _pairingWindow;
    private TvPairingWindow? _tvPairingWindow;
    private AboutWindow? _aboutWindow;
    private bool _exiting;

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool DestroyIcon(IntPtr hIcon);

    protected override async void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);

        _servingIcon = LoadAppIcon();
        _stoppedIcon = CreateGrayscaleIcon(_servingIcon);

        _menu = new Forms.ContextMenuStrip();
        _menu.Opening += async (_, _) =>
        {
            RebuildMenu();
            await _model.RefreshAsync();
            RebuildMenu();
        };

        _trayIcon = new Forms.NotifyIcon
        {
            Icon = _stoppedIcon ?? _servingIcon,
            Text = "HakoCast Server（停止中）",
            ContextMenuStrip = _menu,
            Visible = true,
        };
        // 左クリックでも Mac のメニューバーと同じくメニューを開く
        _trayIcon.MouseUp += (_, args) =>
        {
            if (args.Button != Forms.MouseButtons.Left) return;
            var method = typeof(Forms.NotifyIcon).GetMethod("ShowContextMenu", BindingFlags.Instance | BindingFlags.NonPublic);
            method?.Invoke(_trayIcon, null);
        };

        _model.StateChanged += () => Dispatcher.Invoke(UpdateTrayState);
        SessionEnding += OnSessionEnding;

        RebuildMenu();
        await _model.InitializeAsync(e.Args);
        UpdateTrayState();
    }

    private void UpdateTrayState()
    {
        if (_trayIcon is null) return;
        _trayIcon.Icon = _model.IsServing ? _servingIcon : (_stoppedIcon ?? _servingIcon);
        _trayIcon.Text = _model.IsServing ? "HakoCast Server（配信中）" : "HakoCast Server（停止中）";
        if (_menu is { Visible: true }) RebuildMenu();
    }

    private void RebuildMenu()
    {
        if (_menu is null) return;
        _menu.Items.Clear();

        var header = new Forms.ToolStripMenuItem($"HakoCast Server v{TrayViewModel.Version}") { Enabled = false };
        _menu.Items.Add(header);
        _menu.Items.Add(new Forms.ToolStripSeparator());

        if (_model.StartupError is not null)
        {
            _menu.Items.Add(new Forms.ToolStripMenuItem(_model.StartupError) { Enabled = false });
        }
        else if (_model.Status is { } status)
        {
            var servingItem = new Forms.ToolStripMenuItem("配信")
            {
                Checked = status.Serving,
                Enabled = !_model.IsBusy,
            };
            servingItem.Click += (_, _) => _model.SetServing(!status.Serving);
            _menu.Items.Add(servingItem);

            if (_model.ServingError is not null)
            {
                _menu.Items.Add(new Forms.ToolStripMenuItem(_model.ServingError) { Enabled = false });
            }
            else if (status.ActiveSessions > 0)
            {
                _menu.Items.Add(new Forms.ToolStripMenuItem($"{status.ActiveSessions}台で視聴中") { Enabled = false });
            }

            var qrItem = new Forms.ToolStripMenuItem("QR コードでペアリング…");
            qrItem.Click += (_, _) => ShowSingleWindow(ref _pairingWindow, () => new QrPairingWindow(_model));
            _menu.Items.Add(qrItem);

            var tvItem = new Forms.ToolStripMenuItem("TV とペアリング…");
            tvItem.Click += (_, _) => ShowSingleWindow(ref _tvPairingWindow, () => new TvPairingWindow(_model));
            _menu.Items.Add(tvItem);

            _menu.Items.Add(new Forms.ToolStripSeparator());

            var addFolderItem = new Forms.ToolStripMenuItem("フォルダーを追加…");
            addFolderItem.Click += (_, _) => _model.ChooseFolders();
            _menu.Items.Add(addFolderItem);

            var manageFoldersItem = new Forms.ToolStripMenuItem("フォルダーを管理…");
            manageFoldersItem.Click += (_, _) => ShowSingleWindow(ref _folderWindow, () => new FolderSettingsWindow(_model));
            _menu.Items.Add(manageFoldersItem);

            var rescanItem = new Forms.ToolStripMenuItem("動画一覧を更新")
            {
                ToolTipText = "動画の追加や削除は自動で反映されます。ネットワークドライブなどで反映されないときに使います。",
            };
            rescanItem.Click += (_, _) => _model.Rescan();
            _menu.Items.Add(rescanItem);

            _menu.Items.Add(new Forms.ToolStripSeparator());

            var sleepItem = new Forms.ToolStripMenuItem("配信中は PC をスリープさせない")
            {
                Checked = _model.PreventsSleep,
                ToolTipText = "ノート型の PC は、蓋を閉じるとスリープして配信が止まります。",
            };
            sleepItem.Click += (_, _) => _model.PreventsSleep = !_model.PreventsSleep;
            _menu.Items.Add(sleepItem);

            var loginItem = new Forms.ToolStripMenuItem("サインイン時に自動で起動")
            {
                Checked = _model.LaunchAtLogin,
            };
            loginItem.Click += (_, _) => _model.SetLaunchAtLogin(!_model.LaunchAtLogin);
            _menu.Items.Add(loginItem);
        }
        else
        {
            _menu.Items.Add(new Forms.ToolStripMenuItem("準備中…") { Enabled = false });
        }

        _menu.Items.Add(new Forms.ToolStripSeparator());

        var aboutItem = new Forms.ToolStripMenuItem("HakoCast Server について");
        aboutItem.Click += (_, _) => ShowSingleWindow(ref _aboutWindow, () => new AboutWindow());
        _menu.Items.Add(aboutItem);

        var quitItem = new Forms.ToolStripMenuItem("終了");
        quitItem.Click += async (_, _) => await RequestExitAsync(confirm: true);
        _menu.Items.Add(quitItem);
    }

    private void ShowSingleWindow<T>(ref T? window, Func<T> factory) where T : Window
    {
        if (window is { IsLoaded: true })
        {
            if (window.WindowState == WindowState.Minimized) window.WindowState = WindowState.Normal;
            window.Activate();
            return;
        }
        window = factory();
        window.Show();
        window.Activate();
    }

    private async Task RequestExitAsync(bool confirm)
    {
        if (_exiting) return;
        if (confirm && !_model.ConfirmsStop("HakoCast Server を終了しますか？", "終了する")) return;
        _exiting = true;
        CleanupTray();
        await _model.ShutdownAsync();
        Shutdown();
    }

    // Windows の終了・サインアウト時は確認を出さず、ffmpeg を残さないよう即座に停止する
    private void OnSessionEnding(object sender, SessionEndingCancelEventArgs e)
    {
        if (_exiting) return;
        _exiting = true;
        CleanupTray();
        _model.ShutdownAsync().GetAwaiter().GetResult();
    }

    private void CleanupTray()
    {
        if (_trayIcon is not null)
        {
            _trayIcon.Visible = false;
            _trayIcon.Dispose();
            _trayIcon = null;
        }
        _menu?.Dispose();
        _menu = null;
        _servingIcon?.Dispose();
        _stoppedIcon?.Dispose();
    }

    private static Icon LoadAppIcon()
    {
        var uri = new Uri("pack://application:,,,/Assets/app.ico");
        var info = GetResourceStream(uri);
        if (info is not null)
        {
            using var stream = info.Stream;
            return new Icon(stream, new System.Drawing.Size(32, 32));
        }
        return SystemIcons.Application;
    }

    private static Icon? CreateGrayscaleIcon(Icon source)
    {
        try
        {
            using var bmp = source.ToBitmap();
            using var gray = new Bitmap(bmp.Width, bmp.Height);
            using (var g = Graphics.FromImage(gray))
            {
                var matrix = new ColorMatrix(new[]
                {
                    new[] { 0.30f, 0.30f, 0.30f, 0f, 0f },
                    new[] { 0.59f, 0.59f, 0.59f, 0f, 0f },
                    new[] { 0.11f, 0.11f, 0.11f, 0f, 0f },
                    new[] { 0f,    0f,    0f,    0.65f, 0f },
                    new[] { 0f,    0f,    0f,    0f, 1f },
                });
                using var attrs = new ImageAttributes();
                attrs.SetColorMatrix(matrix);
                g.DrawImage(bmp, new Rectangle(0, 0, bmp.Width, bmp.Height),
                            0, 0, bmp.Width, bmp.Height, GraphicsUnit.Pixel, attrs);
            }
            var hIcon = gray.GetHicon();
            try
            {
                return (Icon)Icon.FromHandle(hIcon).Clone();
            }
            finally
            {
                DestroyIcon(hIcon);
            }
        }
        catch
        {
            return null;
        }
    }
}
