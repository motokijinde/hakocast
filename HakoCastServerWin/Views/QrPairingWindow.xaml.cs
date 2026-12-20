using System.Windows;
using System.Windows.Threading;
using HakoCastServerWin.Services;
using HakoCastServerWin.ViewModels;

namespace HakoCastServerWin.Views;

public partial class QrPairingWindow : Window
{
    private readonly TrayViewModel _model;
    private readonly DispatcherTimer _timer;
    private string? _lastUrl;

    public QrPairingWindow(TrayViewModel model)
    {
        InitializeComponent();
        _model = model;
        _model.StateChanged += OnModelStateChanged;

        // 表示中に PC の IP アドレスが変わったら、QR コードも作り直す
        _timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1) };
        _timer.Tick += async (_, _) =>
        {
            await _model.RefreshAsync();
            UpdateView();
        };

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
        var address = LocalNetwork.Address();
        var url = address is not null ? _model.PairingUrl(address) : null;

        if (url is not null)
        {
            if (url != _lastUrl)
            {
                QrImage.Source = QrCodeGenerator.Image(url);
                _lastUrl = url;
            }
            QrPanel.Visibility = Visibility.Visible;
            OfflinePanel.Visibility = Visibility.Collapsed;
        }
        else
        {
            _lastUrl = null;
            QrImage.Source = null;
            QrPanel.Visibility = Visibility.Collapsed;
            OfflinePanel.Visibility = Visibility.Visible;
            OfflineTitle.Text = _model.IsServing
                ? "PC をネットワークに接続してください"
                : "配信を ON にすると、QR コードが表示されます";
            StartServingButton.Visibility = _model.IsServing ? Visibility.Collapsed : Visibility.Visible;
            StartServingButton.IsEnabled = !_model.IsBusy && _model.Status is not null;
        }

        RotateButton.IsEnabled = _model.Status is not null;
    }

    private void StartServingButton_Click(object sender, RoutedEventArgs e) => _model.SetServing(true);

    private void RotateButton_Click(object sender, RoutedEventArgs e)
    {
        var result = System.Windows.MessageBox.Show(
            this,
            "視聴中の動画は停止します。もう一度視聴するには、新しい QR コードの読み取りが必要です。",
            "すべての端末のペアリングを解除しますか？",
            MessageBoxButton.YesNo,
            MessageBoxImage.Warning,
            MessageBoxResult.No);
        if (result == MessageBoxResult.Yes) _model.RotateToken();
    }
}
