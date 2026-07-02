# 代理池入参 DTO（对齐 NestJS proxy.dto.ts）
# 控制器薄壳：DTO 校验 + 调用 service；可选字段默认 None，service 按 None/未提供区分语义
from typing import Optional

from pydantic import BaseModel


# 传输层配置（三级合并：global <- group <- proxy，None 字段跳过）
class TransportConfigDto(BaseModel):
    tcpNoDelay: Optional[bool] = None
    tcpKeepAlive: Optional[bool] = None
    tcpKeepAliveInitialDelay: Optional[int] = None
    connections: Optional[int] = None
    pipelining: Optional[int] = None
    allowH2: Optional[bool] = None
    keepAliveTimeout: Optional[int] = None
    keepAliveMaxTimeout: Optional[int] = None
    headersTimeout: Optional[int] = None
    bodyTimeout: Optional[int] = None
    socksTimeout: Optional[int] = None
    maxCachedSessions: Optional[int] = None
    tlsFingerprintProfileId: Optional[int] = None
    socksTlsVerify: Optional[bool] = None


# 创建代理
class CreateProxyDto(BaseModel):
    name: str
    url: str
    remark: Optional[str] = None
    baseWeight: Optional[int] = None
    tier: Optional[int] = None
    transportConfig: Optional[TransportConfigDto] = None
    # 业务时区时间字符串(YYYY-MM-DD HH:mm:ss)，service 转 UTC；空串=清除到期
    expiresAt: Optional[str] = None
    fallbackMode: Optional[str] = None
    backupProxyId: Optional[int] = None
    expiryWarnDays: Optional[int] = None


# 更新代理（全部可选）
class UpdateProxyDto(BaseModel):
    name: Optional[str] = None
    url: Optional[str] = None
    status: Optional[int] = None
    remark: Optional[str] = None
    baseWeight: Optional[int] = None
    tier: Optional[int] = None
    transportConfig: Optional[TransportConfigDto] = None
    expiresAt: Optional[str] = None
    fallbackMode: Optional[str] = None
    backupProxyId: Optional[int] = None
    expiryWarnDays: Optional[int] = None


# 批量创建代理（仅 name/url）
class BatchCreateItemDto(BaseModel):
    name: str
    url: str


class BatchCreateProxyDto(BaseModel):
    items: list[BatchCreateItemDto] = []


# 批量检查代理 URL（不需要先创建）
class BatchCheckDto(BaseModel):
    urls: list[str] = []


# 创建分组
class CreateProxyGroupDto(BaseModel):
    name: str
    description: Optional[str] = None
    status: Optional[int] = None
    sort: Optional[int] = None
    transportConfig: Optional[TransportConfigDto] = None


# 更新分组（全部可选）
class UpdateProxyGroupDto(BaseModel):
    name: Optional[str] = None
    description: Optional[str] = None
    status: Optional[int] = None
    sort: Optional[int] = None
    transportConfig: Optional[TransportConfigDto] = None


# 批量获取代理的分组
class ProxiesGroupsDto(BaseModel):
    proxyIds: list[int] = []


# 设置代理的分组
class SetProxyGroupsDto(BaseModel):
    groupIds: list[int] = []


# 更新健康检查配置
class UpdateHealthCheckConfigDto(BaseModel):
    cronEnabled: Optional[bool] = None


# 创建 TLS 指纹配置
class CreateTlsFingerprintProfileDto(BaseModel):
    name: str
    description: Optional[str] = None
    ciphers: Optional[str] = None
    ecdhCurve: Optional[str] = None
    sigalgs: Optional[str] = None
    alpnProtocols: Optional[list[str]] = None
    minVersion: Optional[str] = None
    maxVersion: Optional[str] = None


# 更新 TLS 指纹配置（含 status/sort）
class UpdateTlsFingerprintProfileDto(CreateTlsFingerprintProfileDto):
    name: Optional[str] = None
    status: Optional[int] = None
    sort: Optional[int] = None


# 测试 TLS 指纹配置
class TestTlsFingerprintProfileDto(BaseModel):
    host: str
    port: Optional[int] = None
    profileId: Optional[int] = None


# 压测请求（对齐 NestJS StressTestRequest）
class StressTestRequestDto(BaseModel):
    proxyId: int
    targetUrl: Optional[str] = None
    method: Optional[str] = None
    mode: Optional[str] = None
    concurrency: Optional[int] = None
    totalCount: Optional[int] = None
    durationSec: Optional[int] = None
    timeoutSec: Optional[int] = None
    steps: Optional[list[int]] = None
    stepSeconds: Optional[int] = None
    bandwidthUrl: Optional[str] = None
    bandwidthSamples: Optional[int] = None
    errorThreshold: Optional[float] = None
    latencyThreshold: Optional[float] = None
    socksSamples: Optional[int] = None
    keepAliveSec: Optional[int] = None
