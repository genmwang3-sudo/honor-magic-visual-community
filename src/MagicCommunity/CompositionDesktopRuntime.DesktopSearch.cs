using System.Text.Json;
namespace MagicCommunity;

public sealed partial class CompositionDesktopRuntime
{
    private async Task<object> DesktopStartSearch(JsonElement request)
    {
        if (disposed || !connected || preview || independentSystem is null)
            throw new InvalidOperationException("开始搜索服务尚未就绪。");
        var intent = await ui.InvokeAsync(() =>
        {
            string boardId = Text(request, "board");
            var board = Board(boardId);
            var card = DesktopCards.Require(board, Text(request, "cardId"));
            if (!(bridge?.NativeCardDefinitions ?? catalog.Types).Any(definition => definition.Type == card.Type &&
                definition.Sizes.Any(size => size.Columns == card.Columns && size.Rows == card.Rows)))
                throw new InvalidOperationException("搜索卡片类型尚未安装或尺寸已变化。");
            bool placed = board.Grid?.Placements.ContainsKey(DesktopCards.Key(card)) == true;
            return NativeDesktopStartSearch.Read(request, card.Type, card.Columns, card.Rows,
                visible.Contains(boardId), placed, preview);
        });
        if (request.TryGetProperty("phase", out var phase))
            return await independentSystem.CardResults(intent.Query, Text(request,"board"), Text(request,"cardId"),
                phase.GetString(), request.TryGetProperty("ticket", out var ticket) ? ticket.GetString() : null,
                request.TryGetProperty("choice", out var choice) ? choice.GetInt32() : -1);
        return await independentSystem.OpenDesktopStartSearch(intent.Query,
            JsonSerializer.SerializeToElement(new { x = intent.X, y = intent.Y }));
    }
}
