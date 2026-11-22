# 代理池实体：列定义逐字对齐 init.sql（biz_proxy / biz_proxy_group / biz_proxy_group_rel
#  / biz_tls_fingerprint_profile / biz_proxy_config）
# 这些表无 version 列（对齐 NestJS BaseEntity 已移除 version），故不继承带 version 的 BaseEntity，
# 公共审计字段（create_time/update_time/create_by/update_by/remark）在各实体显式声明
from datetime import datetime

from sqlalchemy import BigInteger, Integer, String, Text, UniqueConstraint
from sqlalchemy.dialects.mysql import JSON
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base


# 代理状态枚举（对齐 ProxyStatus）
PROXY_STATUS_ENABLED = 1
PROXY_STATUS_DISABLED = 2
PROXY_STATUS_FAULT = 3


# 公共审计字段（biz_proxy 系列表无 version 列）
class _AuditMixin:
    tenant_id: Mapped[int] = mapped_column("tenant_id", Integer, default=0)
    create_time: Mapped[datetime] = mapped_column("create_time")
    update_time: Mapped[datetime] = mapped_column("update_time")
    create_by: Mapped[str] = mapped_column("create_by", String(30), default="")
    update_by: Mapped[str] = mapped_column("update_by", String(30), default="")
    remark: Mapped[str] = mapped_column("remark", String(255), default="")


# 代理池（biz_proxy）
class Proxy(Base, _AuditMixin):
    __tablename__ = "biz_proxy"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(100))
    url: Mapped[str] = mapped_column("url", String(500))
    status: Mapped[int] = mapped_column("status", Integer, default=PROXY_STATUS_ENABLED)
    is_healthy: Mapped[int] = mapped_column("is_healthy", Integer, default=1)
    last_health_check: Mapped[datetime | None] = mapped_column("last_health_check", nullable=True)
    health_check_failures: Mapped[int] = mapped_column("health_check_failures", Integer, default=0)
    total_requests: Mapped[int] = mapped_column("total_requests", BigInteger, default=0)
    success_requests: Mapped[int] = mapped_column("success_requests", BigInteger, default=0)
    avg_latency_ms: Mapped[int] = mapped_column("avg_latency_ms", Integer, default=0)
    base_weight: Mapped[int] = mapped_column("base_weight", Integer, default=30)
    tier: Mapped[int] = mapped_column("tier", Integer, default=3)
    soft_concurrency_limit: Mapped[int] = mapped_column("soft_concurrency_limit", Integer, default=0)
    hard_concurrency_limit: Mapped[int] = mapped_column("hard_concurrency_limit", Integer, default=0)
    last_capacity_probe: Mapped[datetime | None] = mapped_column("last_capacity_probe", nullable=True)
    transport_config: Mapped[dict | None] = mapped_column("transport_config", JSON, nullable=True)
    expires_at: Mapped[datetime | None] = mapped_column("expires_at", nullable=True)
    fallback_mode: Mapped[str] = mapped_column("fallback_mode", String(20), default="none")
    backup_proxy_id: Mapped[int | None] = mapped_column("backup_proxy_id", Integer, nullable=True)
    expiry_warn_days: Mapped[int] = mapped_column("expiry_warn_days", Integer, default=0)


# 代理分组（biz_proxy_group）
class ProxyGroup(Base, _AuditMixin):
    __tablename__ = "biz_proxy_group"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(100))
    description: Mapped[str | None] = mapped_column("description", String(500), nullable=True)
    status: Mapped[int] = mapped_column("status", Integer, default=1)
    sort: Mapped[int] = mapped_column("sort", Integer, default=0)
    transport_config: Mapped[dict | None] = mapped_column("transport_config", JSON, nullable=True)


# 代理-分组关联（biz_proxy_group_rel）；程序关联无外键
class ProxyGroupRel(Base, _AuditMixin):
    __tablename__ = "biz_proxy_group_rel"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    proxy_id: Mapped[int] = mapped_column("proxy_id", Integer)
    group_id: Mapped[int] = mapped_column("group_id", Integer)


# TLS 指纹配置（biz_tls_fingerprint_profile）
class TlsFingerprintProfile(Base, _AuditMixin):
    __tablename__ = "biz_tls_fingerprint_profile"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(100))
    description: Mapped[str | None] = mapped_column("description", String(500), nullable=True)
    ciphers: Mapped[str | None] = mapped_column("ciphers", Text, nullable=True)
    ecdh_curve: Mapped[str | None] = mapped_column("ecdh_curve", String(500), nullable=True)
    sigalgs: Mapped[str | None] = mapped_column("sigalgs", String(500), nullable=True)
    alpn_protocols: Mapped[list | None] = mapped_column("alpn_protocols", JSON, nullable=True)
    min_version: Mapped[str | None] = mapped_column("min_version", String(20), nullable=True)
    max_version: Mapped[str | None] = mapped_column("max_version", String(20), nullable=True)
    enable_grease: Mapped[int] = mapped_column("enable_grease", Integer, default=0)
    cipher_suites_raw: Mapped[list | None] = mapped_column("cipher_suites_raw", JSON, nullable=True)
    curves_raw: Mapped[list | None] = mapped_column("curves_raw", JSON, nullable=True)
    point_formats: Mapped[list | None] = mapped_column("point_formats", JSON, nullable=True)
    signature_algs_raw: Mapped[list | None] = mapped_column("signature_algs_raw", JSON, nullable=True)
    supported_versions: Mapped[list | None] = mapped_column("supported_versions", JSON, nullable=True)
    key_share_groups: Mapped[list | None] = mapped_column("key_share_groups", JSON, nullable=True)
    psk_modes: Mapped[list | None] = mapped_column("psk_modes", JSON, nullable=True)
    extensions: Mapped[list | None] = mapped_column("extensions", JSON, nullable=True)
    is_builtin: Mapped[int] = mapped_column("is_builtin", Integer, default=0)
    status: Mapped[int] = mapped_column("status", Integer, default=1)
    sort: Mapped[int] = mapped_column("sort", Integer, default=0)


# 代理池模块配置（biz_proxy_config）；config_key 唯一
class ProxyConfig(Base, _AuditMixin):
    __tablename__ = "biz_proxy_config"
    __table_args__ = (UniqueConstraint("tenant_id", "config_key", name="uk_config_key"),)
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    config_key: Mapped[str] = mapped_column("config_key", String(50))
    config_value: Mapped[str | None] = mapped_column("config_value", String(255), nullable=True)
    description: Mapped[str | None] = mapped_column("description", String(255), nullable=True)
    config_json: Mapped[dict | None] = mapped_column("config_json", JSON, nullable=True)
