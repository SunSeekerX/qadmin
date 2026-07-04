using System.Collections.Concurrent;
using System.Net.WebSockets;
using System.Text;
using System.Text.Json;
using QAdmin.Common;

namespace QAdmin.Infrastructure.Ws;

// 原生 WebSocket 推送（对齐 NestJS WebsocketService）：握手 JWT 认证，维护 userId→连接集合做定向推送。
// 路径 /ws，token 取自 ?token= 或 Sec-WebSocket-Protocol。单实例内存态，多实例定向推送需自接 Redis 广播。
public sealed class WebSocketService
{
    private readonly ConcurrentDictionary<long, ConcurrentDictionary<Guid, WebSocket>> _userSockets = new();

    public int OnlineUserCount => _userSockets.Count;

    // 接管一个已认证连接：注册 → 收循环(仅检测关闭) → 注销
    public async Task HandleAsync(long userId, WebSocket socket)
    {
        var connId = Guid.NewGuid();
        var set = _userSockets.GetOrAdd(userId, _ => new ConcurrentDictionary<Guid, WebSocket>());
        set[connId] = socket;
        try
        {
            var buf = new byte[4096];
            while (socket.State == WebSocketState.Open)
            {
                var r = await socket.ReceiveAsync(new ArraySegment<byte>(buf), CancellationToken.None);
                if (r.MessageType == WebSocketMessageType.Close) break;
            }
        }
        catch (Exception e) { Serilog.Log.ForContext<WebSocketService>().Warning(e, "WebSocket 接收循环异常"); }
        finally
        {
            set.TryRemove(connId, out _);
            if (set.IsEmpty) _userSockets.TryRemove(userId, out _);
            try { if (socket.State == WebSocketState.Open) await socket.CloseAsync(WebSocketCloseStatus.NormalClosure, "", CancellationToken.None); }
            catch { /* ignore */ }
        }
    }

    // 推送给指定用户的所有连接
    public async Task SendToUserAsync(long userId, string @event, object data)
    {
        if (!_userSockets.TryGetValue(userId, out var set)) return;
        var bytes = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new { @event, data }, JsonConfig.Options));
        foreach (var s in set.Values)
            if (s.State == WebSocketState.Open)
                try { await s.SendAsync(bytes, WebSocketMessageType.Text, true, CancellationToken.None); }
                catch (Exception e) { Serilog.Log.ForContext<WebSocketService>().Warning(e, "WebSocket 推送失败"); }
    }

    // 广播给所有连接
    public async Task BroadcastAsync(string @event, object data)
    {
        var bytes = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new { @event, data }, JsonConfig.Options));
        foreach (var set in _userSockets.Values)
            foreach (var s in set.Values)
                if (s.State == WebSocketState.Open)
                    try { await s.SendAsync(bytes, WebSocketMessageType.Text, true, CancellationToken.None); }
                    catch (Exception e) { Serilog.Log.ForContext<WebSocketService>().Warning(e, "WebSocket 广播失败"); }
    }
}
