using System.Collections.Concurrent;
using System.Net.WebSockets;
using System.Text;
using System.Text.Json;
using QAdmin.Common;
using QAdmin.Infrastructure.Jwt;

namespace QAdmin.Infrastructure.Ws;

// 原生 WebSocket 推送（对齐 NestJS WebsocketService）：握手 JWT 认证，维护 userId→连接集合做定向推送。
// 路径 /ws，token 取自 ?token= 或 Sec-WebSocket-Protocol。单实例内存态，多实例定向推送需自接 Redis 广播。
public sealed class WebSocketService
{
    private sealed class Session(WebSocket socket, string token)
    {
        public WebSocket Socket { get; } = socket;
        public string Token { get; } = token;
        public SemaphoreSlim SendLock { get; } = new(1, 1);
    }

    private readonly ConcurrentDictionary<long, ConcurrentDictionary<Guid, Session>> _userSockets = new();
    private readonly IServiceScopeFactory _scopes;

    public WebSocketService(IServiceScopeFactory scopes) => _scopes = scopes;

    public int OnlineUserCount => _userSockets.Count;

    // 接管一个已认证连接：注册 → 收循环(仅检测关闭) → 注销
    public async Task HandleAsync(JwtClaims claims, string token, WebSocket socket)
    {
        var userId = claims.UserId;
        var connId = Guid.NewGuid();
        var set = _userSockets.GetOrAdd(userId, _ => new ConcurrentDictionary<Guid, Session>());
        var session = new Session(socket, token);
        set[connId] = session;
        using var stop = new CancellationTokenSource();
        var keepAlive = KeepAliveAsync(session, claims, stop.Token);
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
            stop.Cancel();
            await keepAlive;
            set.TryRemove(connId, out _);
            if (set.IsEmpty) _userSockets.TryRemove(userId, out _);
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
            try { if (socket.State == WebSocketState.Open) await socket.CloseOutputAsync(WebSocketCloseStatus.NormalClosure, "", timeout.Token); }
            catch { /* ignore */ }
        }
    }

    private async Task KeepAliveAsync(Session session, JwtClaims claims, CancellationToken stop)
    {
        var period = Math.Clamp(claims.IdleSeconds / 3, 15, 900) * 1000;
        while (!stop.IsCancellationRequested && session.Socket.State == WebSocketState.Open)
        {
            var remaining = claims.MaxExpireAt - DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
            try { await Task.Delay((int)Math.Clamp(remaining, 0, period), stop); }
            catch (OperationCanceledException) when (stop.IsCancellationRequested) { return; }
            await SendAuthenticatedAsync(session, null);
        }
    }

    // 推送给指定用户的所有连接
    public async Task SendToUserAsync(long userId, string @event, object data)
    {
        if (!_userSockets.TryGetValue(userId, out var set)) return;
        var bytes = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new { @event, data }, JsonConfig.Options));
        foreach (var s in set.Values)
            await SendAuthenticatedAsync(s, bytes);
    }

    // 广播给所有连接
    public async Task BroadcastAsync(string @event, object data)
    {
        var bytes = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new { @event, data }, JsonConfig.Options));
        foreach (var set in _userSockets.Values)
            foreach (var s in set.Values)
                await SendAuthenticatedAsync(s, bytes);
    }

    private async Task SendAuthenticatedAsync(Session session, byte[]? bytes)
    {
        await session.SendLock.WaitAsync();
        try
        {
            if (session.Socket.State != WebSocketState.Open) return;
            await using var scope = _scopes.CreateAsyncScope();
            await scope.ServiceProvider.GetRequiredService<SessionValidator>().ValidateAsync(session.Token);
            if (bytes == null) return;
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
            if (session.Socket.State == WebSocketState.Open)
                await session.Socket.SendAsync(bytes, WebSocketMessageType.Text, true, timeout.Token);
        }
        catch (ApiException e)
        {
            Serilog.Log.ForContext<WebSocketService>().Debug(e, "WebSocket 会话已失效");
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
            try { await session.Socket.CloseOutputAsync(WebSocketCloseStatus.PolicyViolation, "Session expired", timeout.Token); }
            catch (Exception closeError) { Serilog.Log.ForContext<WebSocketService>().Debug(closeError, "WebSocket 关闭失败"); }
            finally { session.Socket.Abort(); }
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext<WebSocketService>().Warning(e, "WebSocket 推送失败");
            session.Socket.Abort();
        }
        finally { session.SendLock.Release(); }
    }
}
