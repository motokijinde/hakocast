using System.Diagnostics;
using System.Windows;
using HakoCastServerWin.ViewModels;

namespace HakoCastServerWin.Views;

public partial class AboutWindow : Window
{
    private const string SupportUrl = "https://motokijinde.github.io/hakocast/";

    public AboutWindow()
    {
        InitializeComponent();
        VersionText.Text = $"バージョン {TrayViewModel.Version}";
        CopyrightText.Text = TrayViewModel.Copyright;
    }

    private void SupportButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            Process.Start(new ProcessStartInfo(SupportUrl) { UseShellExecute = true });
        }
        catch
        {
        }
    }

    private void LicensesButton_Click(object sender, RoutedEventArgs e)
    {
        var dialog = new LicensesWindow { Owner = this };
        dialog.ShowDialog();
    }
}
