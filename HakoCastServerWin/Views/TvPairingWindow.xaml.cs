using System.Windows;
using System.Windows.Threading;
using HakoCastServerWin.ViewModels;

namespace HakoCastServerWin.Views;

/// <summary>カメラのない TV 向けのペアリング。表示した6桁の番号を TV で入力してもらう。</summary>
public partial class TvPairingWindow : Window
{
    private readonly TrayViewModel _model;
    private readonly DispatcherTimer _timer;
    private string? _code;
    private DateTime _expires = DateTime.MinValue;
    private bool _wasServing;

    public TvPairingWindow(TrayViewModel model)
    {
        InitializeComponent();
        _model = model;
        _model.StateChanged += OnModelStateChanged;
        CodeGuide.Text = $"TV の HakoCast で「{System.Net.Dns.GetHostName()}」を選び、この番号を入力してください";

        _timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1) };
        _timer.Tick += async (_, _) =>
        {
            await _model.RefreshAsync();
            await UpdateViewAsync();
        };

        Loaded += async (_, _) =>
        {
            await _model.RefreshAsync();
            await UpdateViewAsync();
            _timer.Start();
        };
        Closed += async (_, _) =>
        {
            _timer.Stop();
            _model.StateChanged -= OnModelStateChanged;
            await _model.CloseTvPairingAsync();  // 画面を閉じたら、番号は使えなくする
        };
    }

    private void OnModelStateChanged() => Dispatcher.InvokeAsync(async () => await UpdateViewAsync());

    private async Task OpenAsync()
    {
        _code = await _model.OpenTvPairingAsync();
        _expires = DateTime.UtcNow.AddMinutes(5);
    }

    private async Task UpdateViewAsync()
    {
        // 配信を ON にしたら、すぐに番号を出す
        if (_model.IsServing && !_wasServing)
        {
            _wasServing = true;
            await OpenAsync();
        }
        if (!_model.IsServing) _wasServing = false;

        var pairing = _model.Status?.Pairing ?? "closed";
        bool showsCode = _model.IsServing && pairing == "waiting" && _code is not null;
        CodePanel.Visibility = showsCode ? Visibility.Visible : Visibility.Hidden;
        MessagePanel.Visibility = showsCode ? Visibility.Hidden : Visibility.Visible;

        if (showsCode)
        {
            CodeText.Text = $"{_code![..3]} {_code[3..]}";
            var left = Math.Max(0, (int)(_expires - DateTime.UtcNow).TotalSeconds);
            RemainingText.Text = $"あと {left / 60}分{left % 60:00}秒有効です";
            return;
        }
        if (!_model.IsServing)
        {
            MessageTitle.Text = "配信を ON にすると、番号が表示されます";
            ActionButton.Content = "配信を ON にする";
            ActionButton.IsEnabled = !_model.IsBusy && _model.Status is not null;
        }
        else
        {
            MessageTitle.Text = pairing switch
            {
                "paired" => "TV とペアリングしました",
                "locked" => "番号を何度も間違えたため、使えなくなりました",
                _ => "番号の有効期限が切れました",
            };
            ActionButton.Content = pairing == "paired" ? "別の TV とペアリングする" : "新しい番号を表示";
            ActionButton.IsEnabled = true;
        }
    }

    private async void ActionButton_Click(object sender, RoutedEventArgs e)
    {
        if (!_model.IsServing)
        {
            _model.SetServing(true);
            return;
        }
        await OpenAsync();
        await UpdateViewAsync();
    }
}
