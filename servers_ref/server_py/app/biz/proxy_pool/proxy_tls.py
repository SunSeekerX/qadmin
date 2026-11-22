# TLS 指纹配置服务（对齐 NestJS TlsFingerprintService）
# 数据管理（CRUD/list/detail）+ test（按 profile 建 TLS 连接验握手）
# Python ssl 模块只能按 cipher 字符串/版本尽力还原指纹，无法精确复刻浏览器 ClientHello
# 字节序（Go utls 的 cipher_suites_raw/extensions 顺序等），test 走 ssl.SSLContext 尽力实现
import asyncio
import ssl

from sqlalchemy import select

from app.core.redis_keys import TlsFingerprintKeys
from app.core import tenant_context
from app.common.error_code import biz_error
from app.infra.redis import redis
from app.libs import utc_now
from app.log import get_logger

from app.biz.proxy_pool.proxy_entities import TlsFingerprintProfile
from app.biz.proxy_pool.proxy_tenant import scoped, require_owned

logger = get_logger("proxy_pool")


def _to_dict(row: TlsFingerprintProfile) -> dict:
    return {
        "id": row.id,
        "tenantId": row.tenant_id,
        "name": row.name,
        "description": row.description,
        "ciphers": row.ciphers,
        "ecdhCurve": row.ecdh_curve,
        "sigalgs": row.sigalgs,
        "alpnProtocols": row.alpn_protocols,
        "minVersion": row.min_version,
        "maxVersion": row.max_version,
        "enableGrease": row.enable_grease,
        "cipherSuitesRaw": row.cipher_suites_raw,
        "curvesRaw": row.curves_raw,
        "pointFormats": row.point_formats,
        "signatureAlgsRaw": row.signature_algs_raw,
        "supportedVersions": row.supported_versions,
        "keyShareGroups": row.key_share_groups,
        "pskModes": row.psk_modes,
        "extensions": row.extensions,
        "isBuiltin": row.is_builtin,
        "status": row.status,
        "sort": row.sort,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


async def _notify_changed() -> None:
    try:
        version = await redis.incr(TlsFingerprintKeys.version_key)
        await redis.publish(TlsFingerprintKeys.changed_channel, str(version))
    except Exception:
        logger.exception("TLS 指纹变更广播失败")


# ========== CRUD ==========


async def find_all(db) -> list[dict]:
    rows = (await db.execute(scoped(select(TlsFingerprintProfile).order_by(TlsFingerprintProfile.sort.asc(), TlsFingerprintProfile.id.asc()), TlsFingerprintProfile, shared_builtin=True))).scalars().all()
    return [_to_dict(r) for r in rows]


async def find_by_id(db, profile_id: int) -> dict | None:
    row = (await db.execute(scoped(select(TlsFingerprintProfile).where(TlsFingerprintProfile.id == profile_id), TlsFingerprintProfile, shared_builtin=True))).scalar_one_or_none()
    return _to_dict(row) if row is not None else None


async def create(db, dto: dict) -> dict:
    now = utc_now()
    row = TlsFingerprintProfile(
        tenant_id=tenant_context.get_required_tenant_id(),
        name=dto["name"],
        description=dto.get("description"),
        ciphers=dto.get("ciphers"),
        ecdh_curve=dto.get("ecdhCurve"),
        sigalgs=dto.get("sigalgs"),
        alpn_protocols=dto.get("alpnProtocols"),
        min_version=dto.get("minVersion"),
        max_version=dto.get("maxVersion"),
        is_builtin=0,
        status=1,
        sort=0,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    await _notify_changed()
    return {"id": row.id}


async def update(db, profile_id: int, dto: dict) -> dict:
    row = await require_owned(db, TlsFingerprintProfile, profile_id)
    mapping = {
        "name": "name", "description": "description", "ciphers": "ciphers",
        "ecdhCurve": "ecdh_curve", "sigalgs": "sigalgs", "alpnProtocols": "alpn_protocols",
        "minVersion": "min_version", "maxVersion": "max_version", "status": "status", "sort": "sort",
    }
    for dto_key, col in mapping.items():
        if dto.get(dto_key) is not None:
            setattr(row, col, dto[dto_key])
    row.update_time = utc_now()
    await db.flush()
    await _notify_changed()
    return {"success": True}


async def remove(db, profile_id: int) -> dict:
    row = await require_owned(db, TlsFingerprintProfile, profile_id)
    if row.is_builtin == 1:
        raise biz_error("FORBIDDEN")
    from sqlalchemy import delete

    await db.execute(scoped(delete(TlsFingerprintProfile).where(TlsFingerprintProfile.id == profile_id), TlsFingerprintProfile))
    await _notify_changed()
    return {"success": True}


# ========== 测试（按 profile 建 TLS 连接验握手）==========

_VERSION_MAP = {"TLSv1.2": ssl.TLSVersion.TLSv1_2, "TLSv1.3": ssl.TLSVersion.TLSv1_3}


# 同步建立 TLS 连接并返回协商结果（在线程池跑，避免阻塞事件循环）
def _tls_connect_sync(host: str, port: int, profile: dict | None) -> dict:
    import socket

    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    if profile:
        # 尽力还原：cipher 字符串 + 版本范围 + ALPN（Python ssl 不支持 sigalgs/ecdhCurve/扩展顺序精确控制）
        if profile.get("ciphers"):
            try:
                ctx.set_ciphers(profile["ciphers"])
            except ssl.SSLError:
                pass  # 部分 TLS1.3 套件名 OpenSSL 不认，忽略走默认
        if profile.get("minVersion") in _VERSION_MAP:
            ctx.minimum_version = _VERSION_MAP[profile["minVersion"]]
        if profile.get("maxVersion") in _VERSION_MAP:
            ctx.maximum_version = _VERSION_MAP[profile["maxVersion"]]
        if profile.get("alpnProtocols"):
            try:
                ctx.set_alpn_protocols(profile["alpnProtocols"])
            except Exception:
                pass
    with socket.create_connection((host, port), timeout=10) as sock:
        with ctx.wrap_socket(sock, server_hostname=host) as ssock:
            cipher = ssock.cipher()
            return {
                "protocol": ssock.version() or "unknown",
                "cipher": f"{cipher[0]} ({cipher[1]})" if cipher else "unknown",
                "authorized": False,  # verify_mode=CERT_NONE，不校验证书链（对齐 NestJS rejectUnauthorized:false）
            }


async def test_profile(db, host: str, port: int, profile_id: int | None) -> dict:
    profile = None
    if profile_id and profile_id > 0:
        profile = _to_dict(await require_owned(db, TlsFingerprintProfile, profile_id, shared_builtin=True))
    try:
        return await asyncio.to_thread(_tls_connect_sync, host, port, profile)
    except (TimeoutError, OSError) as e:
        logger.warning(f"TLS 握手测试网络失败: {e}")
        kind = "timeout" if isinstance(e, TimeoutError) else "error"
        return {"protocol": kind, "cipher": kind, "authorized": False, "error": str(e) or "Connection timeout"}
    except Exception as e:
        logger.exception("TLS 握手测试失败")
        return {"protocol": "error", "cipher": "error", "authorized": False, "error": str(e)}
