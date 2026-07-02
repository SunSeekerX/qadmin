package com.qadmin.modules.login

import jakarta.servlet.http.HttpServletRequest

// 简单 UA / IP 解析（无第三方库，对齐 Go parseUserAgent + ClientIP）。
object UserAgentParser {

    // 解析浏览器（顺序判断 Edge 必须先于 Chrome，Safari 排除 Chrome）
    fun browser(userAgent: String?): String {
        val ua = (userAgent ?: "").lowercase()
        return when {
            ua.contains("edg") -> "Edge"
            ua.contains("chrome") -> "Chrome"
            ua.contains("firefox") -> "Firefox"
            ua.contains("safari") -> "Safari"
            else -> "Unknown"
        }
    }

    // 解析操作系统
    fun os(userAgent: String?): String {
        val ua = (userAgent ?: "").lowercase()
        return when {
            ua.contains("windows") -> "Windows"
            ua.contains("mac os") -> "macOS"
            ua.contains("android") -> "Android"
            ua.contains("iphone") || ua.contains("ipad") -> "iOS"
            ua.contains("linux") -> "Linux"
            else -> "Unknown"
        }
    }

    // 客户端 IP：X-Forwarded-For 取首个，否则 RemoteAddr
    fun clientIp(request: HttpServletRequest): String {
        val xff = request.getHeader("X-Forwarded-For")
        if (!xff.isNullOrBlank()) return xff.split(",")[0].trim()
        val real = request.getHeader("X-Real-IP")
        if (!real.isNullOrBlank()) return real.trim()
        return request.remoteAddr ?: ""
    }

    // 内网/本地返回 '内网IP'，公网返回 ''（loginLocation 占位，对齐三端无 IP 库时的处理）
    fun loginLocation(ip: String): String {
        if (ip.isBlank()) return ""
        val isInternal = ip == "127.0.0.1" || ip == "::1" || ip.startsWith("10.") ||
            ip.startsWith("192.168.") || isPrivate172(ip)
        return if (isInternal) "内网IP" else ""
    }

    private fun isPrivate172(ip: String): Boolean {
        if (!ip.startsWith("172.")) return false
        val second = ip.split(".").getOrNull(1)?.toIntOrNull() ?: return false
        return second in 16..31
    }
}
