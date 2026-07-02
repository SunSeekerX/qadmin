package com.qadmin.modules.biz.proxy

import java.io.BufferedInputStream
import java.io.InputStream
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URI
import javax.net.ssl.SNIHostName
import javax.net.ssl.SSLParameters
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory

// 代理连接器（JVM 实现，对标 NestJS getUndiciDispatcher / Go dialer）。
// 支持协议：http/https(CONNECT 隧道)、socks5/socks5h(SOCKS5 握手)、socks5+tls(先 TLS 到代理再 SOCKS5)。
// 健康检查/批量检查/质量检测/压测都通过本连接器建隧道 + 可选目标 TLS 后发 HTTP 请求。
//
// TLS 指纹局限（JSSE）：JVM 标准库无法逐字节复刻浏览器 ClientHello（GREASE/扩展顺序/cipher uint16），
// 仅能尽力设置 enabled protocols / cipher suites(OpenSSL 名需映射, 不保证全覆盖) / ALPN。
// 故 TLS profile 的 utls 专用字段(cipherSuitesRaw/extensions 等)在 Kotlin 端不生效，详见 README。
object ProxyConnector {

    data class HttpResult(val statusCode: Int, val body: String)

    // 解析后的代理信息
    private data class ParsedProxy(val scheme: String, val host: String, val port: Int, val user: String?, val pass: String?)

    private fun parse(proxyUrl: String): ParsedProxy {
        val u = URI(proxyUrl)
        val scheme = u.scheme.lowercase()
        if (scheme !in setOf("http", "https", "socks5", "socks5h", "socks5+tls")) {
            throw IllegalArgumentException("不支持的代理协议: $scheme")
        }
        val userInfo = u.userInfo
        var user: String? = null
        var pass: String? = null
        if (userInfo != null) {
            val idx = userInfo.indexOf(':')
            if (idx >= 0) { user = java.net.URLDecoder.decode(userInfo.substring(0, idx), "UTF-8"); pass = java.net.URLDecoder.decode(userInfo.substring(idx + 1), "UTF-8") }
            else user = java.net.URLDecoder.decode(userInfo, "UTF-8")
        }
        val defaultPort = if (scheme.startsWith("socks")) 1080 else if (scheme == "https") 443 else 80
        return ParsedProxy(scheme, u.host, if (u.port > 0) u.port else defaultPort, user, pass)
    }

    // 建立到目标的 TCP 隧道（未做目标 TLS）。返回已连通的 socket。
    fun openTunnel(proxyUrl: String, targetHost: String, targetPort: Int, timeoutMs: Int): Socket {
        val p = parse(proxyUrl)
        return when {
            p.scheme.startsWith("socks") -> {
                val base: Socket = if (p.scheme == "socks5+tls") tlsToProxy(p, timeoutMs) else plainToProxy(p, timeoutMs)
                socks5Handshake(base, p, targetHost, targetPort, timeoutMs)
                base
            }
            else -> {
                val base: Socket = if (p.scheme == "https") tlsToProxy(p, timeoutMs) else plainToProxy(p, timeoutMs)
                httpConnect(base, p, targetHost, targetPort)
                base
            }
        }
    }

    private fun plainToProxy(p: ParsedProxy, timeoutMs: Int): Socket {
        val s = Socket()
        s.connect(InetSocketAddress(p.host, p.port), timeoutMs)
        s.soTimeout = timeoutMs
        s.tcpNoDelay = true
        return s
    }

    private fun tlsToProxy(p: ParsedProxy, timeoutMs: Int): SSLSocket {
        val base = plainToProxy(p, timeoutMs)
        val factory = SSLSocketFactory.getDefault() as SSLSocketFactory
        val ssl = factory.createSocket(base, p.host, p.port, true) as SSLSocket
        // socks5+tls 默认不校验代理证书（自签常见），对齐 NestJS socksTlsVerify 默认 false
        ssl.sslParameters = ssl.sslParameters.apply { /* 不强制 endpoint identification */ }
        ssl.startHandshake()
        ssl.soTimeout = timeoutMs
        return ssl
    }

    // HTTP CONNECT 隧道
    private fun httpConnect(sock: Socket, p: ParsedProxy, targetHost: String, targetPort: Int) {
        val out = sock.getOutputStream()
        val sb = StringBuilder()
        sb.append("CONNECT $targetHost:$targetPort HTTP/1.1\r\nHost: $targetHost:$targetPort\r\n")
        if (p.user != null) {
            val cred = "${p.user}:${p.pass ?: ""}"
            val b64 = java.util.Base64.getEncoder().encodeToString(cred.toByteArray())
            sb.append("Proxy-Authorization: Basic $b64\r\n")
        }
        sb.append("\r\n")
        out.write(sb.toString().toByteArray()); out.flush()
        val statusLine = readLine(sock.getInputStream())
        val code = statusLine.split(" ").getOrNull(1)?.toIntOrNull() ?: 0
        if (code != 200) throw java.io.IOException("CONNECT 隧道失败: $statusLine")
        // 读完剩余响应头
        while (true) { val l = readLine(sock.getInputStream()); if (l.isEmpty()) break }
    }

    // SOCKS5 握手（无认证 / user-pass）+ CONNECT 域名（socks5h 远端解析，等价 socks5+tls）
    private fun socks5Handshake(sock: Socket, p: ParsedProxy, targetHost: String, targetPort: Int, timeoutMs: Int) {
        val out = sock.getOutputStream(); val ins = sock.getInputStream()
        val hasAuth = p.user != null
        // greeting
        if (hasAuth) out.write(byteArrayOf(0x05, 0x02, 0x00, 0x02)) else out.write(byteArrayOf(0x05, 0x01, 0x00))
        out.flush()
        val ver = ins.read(); val method = ins.read()
        if (ver != 0x05) throw java.io.IOException("SOCKS5 握手失败 ver=$ver")
        if (method == 0x02) {
            val u = (p.user ?: "").toByteArray(); val pw = (p.pass ?: "").toByteArray()
            val buf = ArrayList<Byte>(); buf.add(0x01); buf.add(u.size.toByte()); buf.addAll(u.toList()); buf.add(pw.size.toByte()); buf.addAll(pw.toList())
            out.write(buf.toByteArray()); out.flush()
            ins.read(); val authStatus = ins.read()
            if (authStatus != 0x00) throw java.io.IOException("SOCKS5 认证失败")
        } else if (method != 0x00) {
            throw java.io.IOException("SOCKS5 不支持的认证方法 $method")
        }
        // CONNECT，ATYP=3 域名（远端解析）
        val hostBytes = targetHost.toByteArray()
        val req = ArrayList<Byte>()
        req.add(0x05); req.add(0x01); req.add(0x00); req.add(0x03)
        req.add(hostBytes.size.toByte()); req.addAll(hostBytes.toList())
        req.add(((targetPort shr 8) and 0xFF).toByte()); req.add((targetPort and 0xFF).toByte())
        out.write(req.toByteArray()); out.flush()
        val rVer = ins.read(); val rep = ins.read(); ins.read() // RSV
        if (rVer != 0x05 || rep != 0x00) throw java.io.IOException("SOCKS5 CONNECT 失败 rep=$rep")
        val atyp = ins.read()
        val skip = when (atyp) { 0x01 -> 4; 0x04 -> 16; 0x03 -> ins.read(); else -> 0 }
        repeat(skip + 2) { ins.read() } // 跳过 BND.ADDR + BND.PORT
    }

    // 在已建立的隧道 socket 上做目标 TLS（SNI + 可选指纹 opts）
    fun wrapTls(sock: Socket, targetHost: String, targetPort: Int, fp: Map<String, Any?>?): SSLSocket {
        val factory = SSLSocketFactory.getDefault() as SSLSocketFactory
        val ssl = factory.createSocket(sock, targetHost, targetPort, true) as SSLSocket
        applyFingerprint(ssl, targetHost, fp)
        ssl.startHandshake()
        return ssl
    }

    // 尽力应用 TLS 指纹（JSSE 限制见文件头）：protocols / cipher(OpenSSL→JSSE 名尽力) / ALPN / SNI
    private fun applyFingerprint(ssl: SSLSocket, host: String, fp: Map<String, Any?>?) {
        val params: SSLParameters = ssl.sslParameters
        params.serverNames = listOf(SNIHostName(host))
        if (fp != null) {
            (fp["ALPNProtocols"] as? List<*>)?.let { params.applicationProtocols = it.map { p -> p.toString() }.toTypedArray() }
            val min = fp["minVersion"]?.toString(); val max = fp["maxVersion"]?.toString()
            if (min != null || max != null) {
                val versions = mutableListOf<String>()
                // TLSv1.2 / TLSv1.3 区间
                if ((min ?: "TLSv1.2") <= "TLSv1.2") versions.add("TLSv1.2")
                versions.add("TLSv1.3")
                params.protocols = versions.toTypedArray()
            }
        }
        ssl.sslParameters = params
    }

    // 发 HTTP 请求并读取状态码 + body（GET/HEAD/POST...）。targetUrl 决定 host/port/path/scheme。
    fun httpRequest(method: String, targetUrl: String, proxyUrl: String, timeoutMs: Int, fp: Map<String, Any?>?, body: String? = null, extraHeaders: Map<String, String> = emptyMap()): HttpResult {
        val u = URI(targetUrl)
        val https = u.scheme.equals("https", true)
        val host = u.host
        val port = if (u.port > 0) u.port else if (https) 443 else 80
        val path = (u.rawPath?.ifEmpty { "/" } ?: "/") + (u.rawQuery?.let { "?$it" } ?: "")
        var sock = openTunnel(proxyUrl, host, port, timeoutMs)
        try {
            if (https) sock = wrapTls(sock, host, port, fp)
            sock.soTimeout = timeoutMs
            val out: OutputStream = sock.getOutputStream()
            val sb = StringBuilder()
            sb.append("$method $path HTTP/1.1\r\nHost: $host\r\nConnection: close\r\n")
            sb.append("User-Agent: qadmin-kotlin-proxy-check/1.0\r\n")
            for ((k, v) in extraHeaders) sb.append("$k: $v\r\n")
            if (body != null) sb.append("Content-Length: ${body.toByteArray().size}\r\n")
            sb.append("\r\n")
            if (body != null) sb.append(body)
            out.write(sb.toString().toByteArray()); out.flush()
            return readHttpResponse(sock.getInputStream(), method == "HEAD")
        } finally {
            runCatching { sock.close() }
        }
    }

    private fun readHttpResponse(rawIn: InputStream, headOnly: Boolean): HttpResult {
        val ins = BufferedInputStream(rawIn)
        val statusLine = readLine(ins)
        val code = statusLine.split(" ").getOrNull(1)?.toIntOrNull() ?: 0
        var contentLength = -1
        var chunked = false
        while (true) {
            val line = readLine(ins)
            if (line.isEmpty()) break
            val lower = line.lowercase()
            if (lower.startsWith("content-length:")) contentLength = line.substringAfter(":").trim().toIntOrNull() ?: -1
            if (lower.startsWith("transfer-encoding:") && lower.contains("chunked")) chunked = true
        }
        if (headOnly) return HttpResult(code, "")
        val bodyBytes = when {
            chunked -> readChunked(ins)
            contentLength >= 0 -> readN(ins, contentLength)
            else -> ins.readBytes()
        }
        return HttpResult(code, String(bodyBytes))
    }

    private fun readLine(ins: InputStream): String {
        val sb = StringBuilder()
        var prev = -1
        while (true) {
            val c = ins.read()
            if (c == -1) break
            if (prev == '\r'.code && c == '\n'.code) { sb.setLength(sb.length - 1); break }
            sb.append(c.toChar()); prev = c
        }
        return sb.toString()
    }

    private fun readN(ins: InputStream, n: Int): ByteArray {
        val buf = ByteArray(n); var off = 0
        while (off < n) { val r = ins.read(buf, off, n - off); if (r < 0) break; off += r }
        return buf.copyOf(off)
    }

    private fun readChunked(ins: InputStream): ByteArray {
        val out = java.io.ByteArrayOutputStream()
        while (true) {
            val sizeLine = readLine(ins).trim().substringBefore(';')
            val size = sizeLine.toIntOrNull(16) ?: break
            if (size == 0) break
            out.write(readN(ins, size))
            readLine(ins) // trailing CRLF
        }
        return out.toByteArray()
    }
}
