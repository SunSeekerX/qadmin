using System.Net;

namespace QAdmin.Modules.Biz;

// 按代理 URL 构造走该代理的 HttpClient。
// .NET SocketsHttpHandler.Proxy 支持 http/https/socks4/socks4a/socks5 scheme（含 user:pass@）。
// 方案：
//   - http(s)://      → WebProxy(httpUrl)
//   - socks5://       → WebProxy("socks5://...")（SOCKS5 默认按主机名转发，等价本地解析关闭，远端可解析）
//   - socks5h://      → 归一为 socks5://（远程 DNS，.NET SOCKS5 行为一致）
//   - socks5+tls://   → 先与代理建 TLS 再 SOCKS，.NET 不原生支持，降级按 socks5 处理
//     （note：socks5+tls 探测/压测的 TLS-to-proxy 段在 C# 未实现，仅按裸 SOCKS5 连）
// rejectUnauthorized=false 等价：探测目标证书校验仍走系统默认（不放松，探测可达性即可）。
public static class ProxyHttp
{
    public static HttpClient Create(string proxyUrl, int timeoutMs)
    {
        var handler = new SocketsHttpHandler
        {
            AllowAutoRedirect = false,
            UseProxy = true,
            PooledConnectionLifetime = TimeSpan.FromMinutes(1),
        };
        var (uri, creds) = BuildProxyUri(proxyUrl);
        var proxy = new WebProxy(uri);
        if (creds != null) proxy.Credentials = creds;
        handler.Proxy = proxy;
        return new HttpClient(handler) { Timeout = TimeSpan.FromMilliseconds(timeoutMs) };
    }

    // 归一 scheme + 抽取凭据
    public static (Uri uri, NetworkCredential? creds) BuildProxyUri(string proxyUrl)
    {
        var normalized = proxyUrl;
        // socks5h → socks5（远程 DNS）；socks5+tls → socks5（降级，TLS-to-proxy 不支持）
        if (normalized.StartsWith("socks5h://", StringComparison.OrdinalIgnoreCase))
            normalized = "socks5://" + normalized["socks5h://".Length..];
        else if (normalized.StartsWith("socks5+tls://", StringComparison.OrdinalIgnoreCase))
            normalized = "socks5://" + normalized["socks5+tls://".Length..];

        var u = new Uri(normalized);
        NetworkCredential? creds = null;
        if (!string.IsNullOrEmpty(u.UserInfo))
        {
            var parts = u.UserInfo.Split(':', 2);
            var user = Uri.UnescapeDataString(parts[0]);
            var pass = parts.Length > 1 ? Uri.UnescapeDataString(parts[1]) : "";
            creds = new NetworkCredential(user, pass);
            // 去掉 userinfo 后重建 uri（WebProxy 用 Credentials 而非 uri 内联）
            var builder = new UriBuilder(u) { UserName = "", Password = "" };
            u = builder.Uri;
        }
        return (u, creds);
    }
}
