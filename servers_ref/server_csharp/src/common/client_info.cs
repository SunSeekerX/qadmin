using Microsoft.AspNetCore.Http;

namespace QAdmin.Common;

// 从请求解析 IP / 浏览器 / 操作系统 / 归属地（在线用户与登录日志用）
public static class ClientInfo
{
    public static string GetIp(HttpContext ctx)
    {
        var xff = ctx.Request.Headers["X-Forwarded-For"].FirstOrDefault();
        if (!string.IsNullOrEmpty(xff))
            return xff.Split(',')[0].Trim();
        var real = ctx.Request.Headers["X-Real-IP"].FirstOrDefault();
        if (!string.IsNullOrEmpty(real)) return real.Trim();
        var ip = ctx.Connection.RemoteIpAddress?.ToString() ?? "";
        return ip.StartsWith("::ffff:") ? ip[7..] : ip;
    }

    public static string GetLocation(string ip)
    {
        if (string.IsNullOrEmpty(ip) || ip == "127.0.0.1" || ip == "::1"
            || ip.StartsWith("192.168.") || ip.StartsWith("10.") || ip.StartsWith("172."))
            return "内网IP";
        return "未知";
    }

    public static string GetBrowser(string ua)
    {
        if (string.IsNullOrEmpty(ua)) return "Unknown";
        if (ua.Contains("Edg")) return "Edge";
        if (ua.Contains("OPR") || ua.Contains("Opera")) return "Opera";
        if (ua.Contains("Firefox")) return "Firefox";
        if (ua.Contains("Chrome")) return "Chrome";
        if (ua.Contains("Safari")) return "Safari";
        if (ua.Contains("MSIE") || ua.Contains("Trident")) return "IE";
        return "Unknown";
    }

    public static string GetOs(string ua)
    {
        if (string.IsNullOrEmpty(ua)) return "Unknown";
        if (ua.Contains("Windows NT 10")) return "Windows 10";
        if (ua.Contains("Windows")) return "Windows";
        if (ua.Contains("Mac OS")) return "Mac OS";
        if (ua.Contains("Android")) return "Android";
        if (ua.Contains("iPhone") || ua.Contains("iPad")) return "iOS";
        if (ua.Contains("Linux")) return "Linux";
        return "Unknown";
    }
}
