# 代理池核心：纯函数 + 纯数据（无 DB/Redis 依赖），对齐 NestJS proxy_pool_core.ts
# py 为管理端，不承载数据面选路（alias table/熔断器在数据面 NestJS/Go 运行），
# 此处只保留管理端用得到的纯逻辑：传输层三级配置合并、默认值、URL 校验、错误分类

import re

from app.log import get_logger

logger = get_logger("proxy_pool")

# 默认传输层配置（对齐 NestJS DEFAULT_TRANSPORT_CONFIG）
DEFAULT_TRANSPORT_CONFIG: dict = {
    "tcpNoDelay": True,
    "tcpKeepAlive": True,
    "tcpKeepAliveInitialDelay": 30_000,
    "connections": 240,
    "pipelining": 1,
    "allowH2": False,
    "keepAliveTimeout": 90_000,
    "keepAliveMaxTimeout": 600_000,
    "headersTimeout": 120_000,
    "bodyTimeout": 600_000,
    "socksTimeout": 10_000,
    "maxCachedSessions": 100,
    "tlsFingerprintProfileId": 0,
    "socksTlsVerify": False,
}

# 允许的代理协议（socks4 已移除，仅 socks5 家族 + http/https）[人工决策-2026-06-08 03:13:58]
_URL_PATTERN = re.compile(
    r"^(https?|socks5\+tls|socks5h|socks5)://([^:@]+:[^:@]+@)?[^:/?#]+:\d+$", re.IGNORECASE
)


# 去掉 None 字段（合并前过滤，None 不覆盖下层）
def _filter_defined(obj: dict | None) -> dict:
    if not obj:
        return {}
    return {k: v for k, v in obj.items() if v is not None}


# 三级配置合并：global <- group <- proxy（对齐 resolveTransportConfig）
def resolve_transport_config(global_cfg: dict | None, group_cfg: dict | None, proxy_cfg: dict | None) -> dict:
    return {
        **DEFAULT_TRANSPORT_CONFIG,
        **_filter_defined(global_cfg),
        **_filter_defined(group_cfg),
        **_filter_defined(proxy_cfg),
    }


# 清洗 transportConfig：去掉 None 字段，空 dict 返回 None（不存数据库）
def sanitize_transport_config(tc: dict | None) -> dict | None:
    cleaned = _filter_defined(tc)
    return cleaned if cleaned else None


# 代理 URL 格式校验（批量创建/批量检查用）
def is_valid_proxy_url(url: str) -> bool:
    return bool(url) and bool(_URL_PATTERN.match(url.strip()))


# 脱敏代理 URL（去除凭据），健康历史/压测结果展示用
def mask_proxy_url(url: str) -> str:
    try:
        from urllib.parse import urlsplit, urlunsplit

        parts = urlsplit(url)
        if parts.username or parts.password:
            host = parts.hostname or ""
            if parts.port:
                host = f"{host}:{parts.port}"
            netloc = f"***:***@{host}"
            return urlunsplit((parts.scheme, netloc, parts.path, parts.query, parts.fragment))
        return url
    except Exception:
        logger.exception("mask_proxy_url 失败")
        return url


# 按 HTTP 状态码归类代理错误类型（对齐 classifyProxyErrorFromStatus，供健康/质量诊断）
def classify_proxy_error_from_status(status: int | None) -> str:
    if status is None:
        return "other"
    if status == 429:
        return "429"
    if status == 403:
        return "403"
    if 500 <= status < 600:
        return "5xx"
    return "other"


# 按异常归类代理错误类型（对齐 classifyProxyError 的传输层口径）
def classify_proxy_error(err: BaseException) -> str:
    msg = str(err) or ""
    low = msg.lower()
    if any(k in low for k in ("timeout", "timed out", "deadline")):
        return "timeout"
    if "refused" in low or "connecterror" in low:
        return "connect"
    if any(k in low for k in ("tls", "certificate", "ssl", "x509")):
        return "tls"
    if any(k in low for k in ("getaddrinfo", "name or service", "nodename", "dns")):
        return "dns"
    if "reset" in low or "broken pipe" in low:
        return "connect"
    return "other"
