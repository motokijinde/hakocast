using System.Runtime.InteropServices;

namespace HakoCastServerWin.Services;

/// <summary>アイドル状態でのスリープを防ぐ。ノート型の蓋を閉じた場合のスリープは防げない。</summary>
public sealed class SleepPreventer
{
    [Flags]
    private enum ExecutionState : uint
    {
        EsSystemRequired = 0x00000001,
        EsContinuous = 0x80000000,
    }

    [DllImport("kernel32.dll")]
    private static extern ExecutionState SetThreadExecutionState(ExecutionState esFlags);

    private bool _active;

    public void Set(bool enabled)
    {
        if (enabled && !_active)
        {
            SetThreadExecutionState(ExecutionState.EsContinuous | ExecutionState.EsSystemRequired);
            _active = true;
        }
        else if (!enabled && _active)
        {
            SetThreadExecutionState(ExecutionState.EsContinuous);
            _active = false;
        }
    }
}
