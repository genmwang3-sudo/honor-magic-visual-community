namespace MagicCommunity;

public sealed partial class AppController
{
    private NativeStartStyleStatus? startStyleStatus;
    internal NativeStartStyleStatus StartStyleStatus => startStyleStatus ?? NativeStartStyleStatus.Disabled;
    internal event Action? StartStyleStatusChanged;
    internal void SetStartStyleStatus(NativeStartStyleStatus value)
    {
        if (value == StartStyleStatus) return;
        startStyleStatus = value;
        StartStyleStatusChanged?.Invoke();
    }
}
