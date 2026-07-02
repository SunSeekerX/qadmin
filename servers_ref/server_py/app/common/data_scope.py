# 数据权限范围依赖：对齐 NestJS DataScopeInterceptor
# 读 Redis 角色缓存(含 dataScope) + 部门 id，按角色 data_scope 拼 SQL 片段；admin 或 data_scope=1 不限(返回 "")
# data_scope: 1全部 2自定义部门 3本部门 4本部门及以下 5仅本人；无部门用户降级为仅本人；fail-closed 默认仅本人
import json
import re

from fastapi import Depends

from app.common.deps import get_current_user
from app.core.redis_keys import AdminKeys
from app.core.response import ApiException
from app.infra.redis import redis

_ALIAS_RE = re.compile(r"^[a-z][a-z0-9_]*$", re.IGNORECASE)


def data_scope(dept_alias: str, user_alias: str):
    # 别名白名单校验，防 SQL 注入（对齐 NestJS aliasPattern 校验）
    if not _ALIAS_RE.match(dept_alias) or not _ALIAS_RE.match(user_alias):
        raise ValueError("非法数据范围别名")

    async def _dep(user: dict = Depends(get_current_user)) -> str:
        user_id = user["userId"]
        roles_raw = await redis.get(AdminKeys.roles(user_id))
        if roles_raw is None:
            raise ApiException("登录状态已过期", 401)
        roles = json.loads(roles_raw)
        if any(r.get("roleKey") == "admin" for r in roles):
            return ""  # 超管不受数据范围限制

        dept_id_raw = await redis.get(AdminKeys.dept_id(user_id))
        if dept_id_raw is None:
            raise ApiException("登录状态已过期", 401)
        has_dept = False
        dept_id = 0
        try:
            dept_id = int(dept_id_raw)
            has_dept = True
        except (TypeError, ValueError):
            has_dept = False

        parts: list[str] = []
        for role in roles:
            ds = role.get("dataScope")
            role_id = int(role.get("roleId"))
            if ds == "1":
                return ""  # 全部数据权限，直接放开
            if ds == "2":
                parts.append(f" OR {dept_alias}.dept_id IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = {role_id} )")
            elif ds == "3":
                parts.append(f" OR {dept_alias}.dept_id = {dept_id}" if has_dept else f" OR {user_alias}.user_id = {user_id}")
            elif ds == "4":
                parts.append(
                    f" OR {dept_alias}.dept_id IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%.{dept_id}.%')"
                    if has_dept else f" OR {user_alias}.user_id = {user_id}"
                )
            elif ds == "5":
                parts.append(f" OR {user_alias}.user_id = {user_id}")

        sql = "".join(parts)
        if not sql:
            # fail-closed：非 admin 且无任何数据权限规则时，只能看自己的数据
            sql = f" OR {user_alias}.user_id = {user_id}"
        return "(" + sql[4:] + ")"

    return _dep
