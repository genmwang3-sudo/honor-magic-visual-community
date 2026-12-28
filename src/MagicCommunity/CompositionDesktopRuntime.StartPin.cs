using System.Text.Json;
namespace MagicCommunity;

public sealed partial class CompositionDesktopRuntime
{
    private async Task CompleteDesktopStartPin(object? result)
    {
        if(result is null)return;
        var data=JsonSerializer.SerializeToElement(result);
        if(!data.TryGetProperty("startPin",out var receiptData)||receiptData.ValueKind==JsonValueKind.Null)return;
        var receipt=receiptData.Deserialize<DesktopStartPinReceipt>(new JsonSerializerOptions(JsonSerializerDefaults.Web))??throw new System.IO.InvalidDataException("固定回执无效。");
        await Send(new{type="card-notice",title="固定到开始",text="正在确认社区版和 Windows 固定状态…"});
        var outcome=independentSystem is null
            ?new DesktopStartPinOutcome("unavailable","unknown","系统界面尚未就绪，Windows 固定结果请在原生开始中核对。")
            :await independentSystem.CompleteDesktopStartPin(receipt);
        controller.Log("desktop_start_pin_result",new{outcome.Community,outcome.Windows});
        await Send(new{type="card-notice",title="固定到开始",text=outcome.Text});
    }
}
