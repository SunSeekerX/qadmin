# 后台用户界面偏好服务（对齐 NestJS SysUiPrefService）
# 单表 sys_ui_pref，按 user_id 唯一存一张分页偏好 JSON 映射 {位置key: pageSize}
import json

from sqlalchemy import select, update

from app.libs import utc_now
from app.log import get_logger
from app.modules.system.sys_ui_pref_entities import SysUiPref

logger = get_logger("SysUiPref")


# 读取用户分页偏好映射 {位置key: pageSize}；无记录或解析失败返回空映射（DB JSON 列是系统边界，解析失败兜底）
async def get_pagination(db, user_id: int) -> dict:
    row = (await db.execute(select(SysUiPref).where(SysUiPref.user_id == user_id))).scalar_one_or_none()
    if not row or not row.pagination:
        return {}
    try:
        return json.loads(row.pagination)
    except Exception:
        logger.exception("分页偏好 JSON 解析失败")
        return {}


# 保存单个位置选择的 pageSize（读-改-写整张 JSON 映射；同一用户并发改偏好可忽略，对齐 NestJS setPagination）
async def set_pagination(db, user_id: int, key: str, size: int) -> None:
    row = (await db.execute(select(SysUiPref).where(SysUiPref.user_id == user_id))).scalar_one_or_none()
    now = utc_now()
    if not row:
        new_row = SysUiPref(
            user_id=user_id,
            pagination=json.dumps({key: size}),
            create_by="",
            update_by="",
            remark="",
            create_time=now,
            update_time=now,
        )
        db.add(new_row)
        await db.commit()
        return
    try:
        mapping = json.loads(row.pagination or "{}")
    except Exception:
        logger.exception("分页偏好 JSON 解析失败")
        mapping = {}
    mapping[key] = size
    await db.execute(
        update(SysUiPref).where(SysUiPref.id == row.id).values(pagination=json.dumps(mapping), update_time=now)
    )
    await db.commit()
