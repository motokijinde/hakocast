using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace HakoCastServerWin.Bridge;

public sealed record CoreFolder(
    [property: JsonPropertyName("id")] long Id,
    [property: JsonPropertyName("name")] string Name,
    [property: JsonPropertyName("path")] string Path,
    [property: JsonPropertyName("online")] bool Online,
    [property: JsonPropertyName("scanning")] bool Scanning,
    [property: JsonPropertyName("video_count")] int VideoCount);

public sealed record CoreStatus(
    [property: JsonPropertyName("serving")] bool Serving,
    [property: JsonPropertyName("port")] int Port,
    [property: JsonPropertyName("server_id")] string ServerId,
    [property: JsonPropertyName("token")] string Token,
    [property: JsonPropertyName("pairing")] string Pairing,  // TV 向けの番号："closed"・"waiting"・"paired"・"locked"・"expired"
    [property: JsonPropertyName("active_sessions")] int ActiveSessions,
    [property: JsonPropertyName("folders")] IReadOnlyList<CoreFolder> Folders)
{
    public bool ValueEquals(CoreStatus? other)
    {
        if (other is null) return false;
        if (Serving != other.Serving || Port != other.Port || ServerId != other.ServerId ||
            Token != other.Token || Pairing != other.Pairing || ActiveSessions != other.ActiveSessions ||
            Folders.Count != other.Folders.Count)
        {
            return false;
        }
        for (int i = 0; i < Folders.Count; i++)
        {
            if (Folders[i] != other.Folders[i]) return false;
        }
        return true;
    }
}

public sealed class CoreException : Exception
{
    public CoreException(string message) : base(message) { }
}

/// <summary>core_api.h のラッパー。完了まで待つ関数があるため、すべて順番にバックグラウンドで実行する。</summary>
public sealed class CoreEngineBridge
{
    private readonly SemaphoreSlim _gate = new(1, 1);
    private IntPtr _engine = IntPtr.Zero;

    public Task OpenAsync(string dataDirectory, string cacheDirectory, string ffmpeg, string ffprobe) =>
        RunAsync(() =>
        {
            var dataPtr = CoreApi.ToUtf8Ptr(dataDirectory);
            var cachePtr = CoreApi.ToUtf8Ptr(cacheDirectory);
            var ffmpegPtr = CoreApi.ToUtf8Ptr(ffmpeg);
            var ffprobePtr = CoreApi.ToUtf8Ptr(ffprobe);
            try
            {
                var config = new CoreApi.HcConfig
                {
                    DataDir = dataPtr,
                    CacheDir = cachePtr,
                    FfmpegPath = ffmpegPtr,
                    FfprobePath = ffprobePtr,
                };
                _engine = CoreApi.hc_create(ref config, out var error);
                if (_engine == IntPtr.Zero)
                    throw new CoreException(CoreApi.TakeString(error) ?? "サーバーを準備できませんでした");
            }
            finally
            {
                Marshal.ZeroFreeCoTaskMemUTF8(dataPtr);
                Marshal.ZeroFreeCoTaskMemUTF8(cachePtr);
                Marshal.ZeroFreeCoTaskMemUTF8(ffmpegPtr);
                Marshal.ZeroFreeCoTaskMemUTF8(ffprobePtr);
            }
            return true;
        });

    /// <summary>変換中の ffmpeg も含めて終了させる。</summary>
    public async Task CloseAsync()
    {
        try
        {
            await RunAsync(() =>
            {
                if (_engine != IntPtr.Zero)
                {
                    CoreApi.hc_destroy(_engine);
                    _engine = IntPtr.Zero;
                }
                return true;
            }).ConfigureAwait(false);  // 終了時は UI スレッドが完了を待って止まるため、UI スレッドに戻ると固まる
        }
        catch
        {
        }
    }

    /// <summary>戻り値は実際に使われたポート。</summary>
    public Task<int> StartAsync(int port) =>
        WithEngineAsync(e =>
        {
            int p = CoreApi.hc_start(e, port);
            if (p < 0) throw new CoreException("配信を開始できませんでした");
            return p;
        });

    public Task StopAsync() =>
        WithEngineAsync(e =>
        {
            CoreApi.hc_stop(e);
            return true;
        });

    public Task AddFolderAsync(string path) =>
        WithEngineAsync(e =>
        {
            var pathPtr = CoreApi.ToUtf8Ptr(path);
            try
            {
                if (CoreApi.hc_add_folder(e, pathPtr, out var error) < 0)
                    throw new CoreException(CoreApi.TakeString(error) ?? "フォルダを追加できませんでした");
            }
            finally
            {
                Marshal.ZeroFreeCoTaskMemUTF8(pathPtr);
            }
            return true;
        });

    public Task RemoveFolderAsync(long id) =>
        WithEngineAsync(e =>
        {
            CoreApi.hc_remove_folder(e, id);
            return true;
        });

    public Task RescanAllAsync() =>
        WithEngineAsync(e =>
        {
            CoreApi.hc_rescan(e, 0);
            return true;
        });

    public Task RotateTokenAsync() =>
        WithEngineAsync(e =>
        {
            if (CoreApi.hc_rotate_token(e) != 0)
                throw new CoreException("ペアリングを解除できませんでした");
            return true;
        });

    /// <summary>TV 向けの6桁の番号を作る。前の番号は使えなくなる。</summary>
    public Task<string> OpenPairingAsync() =>
        WithEngineAsync(e => CoreApi.TakeString(CoreApi.hc_open_pairing(e)) ?? throw new CoreException("番号を作れませんでした"));

    public Task ClosePairingAsync() =>
        WithEngineAsync(e =>
        {
            CoreApi.hc_close_pairing(e);
            return true;
        });

    public Task<CoreStatus> StatusAsync() =>
        WithEngineAsync(e =>
        {
            var json = CoreApi.TakeString(CoreApi.hc_status_json(e))
                ?? throw new CoreException("状態を取得できませんでした");
            return JsonSerializer.Deserialize<CoreStatus>(json)
                ?? throw new CoreException("状態を取得できませんでした");
        });

    private Task<T> WithEngineAsync<T>(Func<IntPtr, T> body) =>
        RunAsync(() =>
        {
            if (_engine == IntPtr.Zero)
                throw new CoreException("サーバーの準備ができていません");
            return body(_engine);
        });

    private async Task<T> RunAsync<T>(Func<T> body)
    {
        await _gate.WaitAsync().ConfigureAwait(false);
        try
        {
            return await Task.Run(body).ConfigureAwait(false);
        }
        finally
        {
            _gate.Release();
        }
    }
}
