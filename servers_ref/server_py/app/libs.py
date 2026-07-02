# 第三方库统一导出层（对齐项目规则：三方库集中在 libs 导出，项目内 from app.libs import xxx）
# 仅放跨模块复用的三方能力封装，避免各处散落 import

import os
from datetime import datetime, timedelta, timezone

import bcrypt
import jwt

__all__ = ["bcrypt", "jwt", "utc_now", "format_biz_time", "parse_time_string", "BIZ_TZ"]

# 业务时区：通过 BIZ_TIMEZONE 环境变量配置（默认 Asia/Shanghai = UTC+8）
_tz_name = os.environ.get("BIZ_TIMEZONE", "Asia/Shanghai")
try:
    import zoneinfo
    BIZ_TZ = zoneinfo.ZoneInfo(_tz_name)
except Exception:
    BIZ_TZ = timezone(timedelta(hours=8))


# 当前 UTC 时间（服务器 UTC，DB 存 UTC）
def utc_now() -> datetime:
    return datetime.now(timezone.utc).replace(tzinfo=None)


# 业务时区字符串 -> UTC datetime（前端提交业务时区时间，DB 存 UTC，统一转换入口）
def parse_time_string(value: str) -> datetime | None:
    if not value:
        return None
    value = value.strip()
    fmt = "%Y-%m-%d %H:%M:%S" if " " in value else "%Y-%m-%d"
    naive = datetime.strptime(value, fmt)
    aware = naive.replace(tzinfo=BIZ_TZ)
    return aware.astimezone(timezone.utc).replace(tzinfo=None)


# 格式化为业务时区字符串 YYYY-MM-DD HH:mm:ss（前端展示用，DB 仍存 UTC）
def format_biz_time(value: datetime) -> str:
    aware = value.replace(tzinfo=timezone.utc)
    return aware.astimezone(BIZ_TZ).strftime("%Y-%m-%d %H:%M:%S")
