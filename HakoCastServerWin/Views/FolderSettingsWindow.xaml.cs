using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Threading;
using HakoCastServerWin.Bridge;
using HakoCastServerWin.ViewModels;
using ContextMenu = System.Windows.Controls.ContextMenu;
using MenuItem = System.Windows.Controls.MenuItem;

namespace HakoCastServerWin.Views;

public partial class FolderSettingsWindow : Window
{
    private sealed record FolderRow(long Id, string Name, string Path, bool Online, bool Scanning, int VideoCount)
    {
        public string IconGlyph => Online ? "\uE8B7" : "\uE7BA";
        public string VideoCountText => Scanning ? "確認中…" : $"{VideoCount}本";
        public string SubText => Online ? Path : $"見つかりません（未接続か、アクセスできません） — {Path}";
    }

    private readonly TrayViewModel _model;
    private readonly DispatcherTimer _timer;

    public FolderSettingsWindow(TrayViewModel model)
    {
        InitializeComponent();
        _model = model;
        _model.StateChanged += OnModelStateChanged;

        _timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1) };
        _timer.Tick += async (_, _) => await _model.RefreshAsync();

        Loaded += async (_, _) =>
        {
            UpdateView();
            await _model.RefreshAsync();
            _timer.Start();
        };
        Closed += (_, _) =>
        {
            _timer.Stop();
            _model.StateChanged -= OnModelStateChanged;
        };
    }

    private void OnModelStateChanged() => Dispatcher.Invoke(UpdateView);

    private void UpdateView()
    {
        long? selectedId = (FoldersList.SelectedItem as FolderRow)?.Id;
        var folders = _model.Status?.Folders ?? Array.Empty<CoreFolder>();
        var rows = folders
            .Select(f => new FolderRow(f.Id, f.Name, f.Path, f.Online, f.Scanning, f.VideoCount))
            .ToList();

        FoldersList.ItemsSource = rows;
        if (selectedId is not null)
        {
            FoldersList.SelectedItem = rows.FirstOrDefault(r => r.Id == selectedId.Value);
        }

        EmptyText.Text = _model.StartupError ?? "ここにフォルダーをドラッグするか、「フォルダーを追加」から選んでください";
        EmptyOverlay.Visibility = rows.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        AddButton.IsEnabled = _model.Status is not null;
    }

    private void AddButton_Click(object sender, RoutedEventArgs e) => _model.ChooseFolders(this);

    private void FoldersList_MouseDoubleClick(object sender, MouseButtonEventArgs e)
    {
        if (FoldersList.SelectedItem is FolderRow { Online: true } folder) Reveal(folder);
    }

    private void MoreButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not System.Windows.Controls.Button btn || btn.DataContext is not FolderRow folder) return;
        FoldersList.SelectedItem = folder;

        var menu = new ContextMenu { PlacementTarget = btn, Placement = PlacementMode.Bottom };
        var revealItem = new MenuItem { Header = "エクスプローラーで表示", IsEnabled = folder.Online };
        revealItem.Click += (_, _) => Reveal(folder);
        var removeItem = new MenuItem { Header = "登録を解除…" };
        removeItem.Click += (_, _) => ConfirmAndRemove(folder);
        menu.Items.Add(revealItem);
        menu.Items.Add(removeItem);
        menu.IsOpen = true;
    }

    private void ItemContextMenu_Opened(object sender, RoutedEventArgs e)
    {
        if (sender is ContextMenu { DataContext: FolderRow folder })
        {
            FoldersList.SelectedItem = folder;
        }
    }

    private void RevealItem_Click(object sender, RoutedEventArgs e)
    {
        if (sender is MenuItem { DataContext: FolderRow { Online: true } folder }) Reveal(folder);
    }

    private void RemoveItem_Click(object sender, RoutedEventArgs e)
    {
        if (sender is MenuItem { DataContext: FolderRow folder }) ConfirmAndRemove(folder);
    }

    private void Window_KeyDown(object sender, System.Windows.Input.KeyEventArgs e)
    {
        if (e.Key == Key.Delete && FoldersList.SelectedItem is FolderRow folder) ConfirmAndRemove(folder);
    }

    private void ConfirmAndRemove(FolderRow folder)
    {
        var result = System.Windows.MessageBox.Show(
            this,
            "このフォルダーの視聴履歴も削除されます。動画ファイルは削除されません。",
            $"「{folder.Name}」の登録を解除しますか？",
            MessageBoxButton.YesNo,
            MessageBoxImage.Warning,
            MessageBoxResult.No);
        if (result == MessageBoxResult.Yes) _model.RemoveFolder(folder.Id);
    }

    private static void Reveal(FolderRow folder)
    {
        try
        {
            Process.Start(new ProcessStartInfo("explorer.exe", $"\"{folder.Path}\"") { UseShellExecute = true });
        }
        catch
        {
        }
    }

    private static List<string> DroppedDirectories(System.Windows.DragEventArgs e)
    {
        if (!e.Data.GetDataPresent(System.Windows.DataFormats.FileDrop)) return new();
        if (e.Data.GetData(System.Windows.DataFormats.FileDrop) is not string[] paths) return new();
        return paths.Where(Directory.Exists).ToList();
    }

    private void Window_DragOver(object sender, System.Windows.DragEventArgs e)
    {
        bool ok = _model.Status is not null && DroppedDirectories(e).Count > 0;
        e.Effects = ok ? System.Windows.DragDropEffects.Copy : System.Windows.DragDropEffects.None;
        DropOverlay.Visibility = ok ? Visibility.Visible : Visibility.Collapsed;
        e.Handled = true;
    }

    private void Window_DragLeave(object sender, System.Windows.DragEventArgs e)
    {
        DropOverlay.Visibility = Visibility.Collapsed;
    }

    private void Window_Drop(object sender, System.Windows.DragEventArgs e)
    {
        DropOverlay.Visibility = Visibility.Collapsed;
        var dirs = DroppedDirectories(e);
        if (_model.Status is not null && dirs.Count > 0) _model.AddFolders(dirs);
    }
}
