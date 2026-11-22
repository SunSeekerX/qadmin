# 用户管理路由（对齐 NestJS UserController，路径绝对 /system/user）
# 静态/子资源路径 list / (空) / profile / pref / export / importTemplate / importData / authRole 必须声明在 /{userId} 之前，避免被路径参数吞掉
import os
from typing import Optional
from uuid import uuid4

from fastapi import APIRouter, Depends, File, Form, Query, UploadFile
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.data_scope import data_scope
from app.common.deps import get_current_user, repeat_submit, require_perm
from app.common.excel import build_xlsx, parse_xlsx, xlsx_response
from app.common.oper_log import oper_log
from app.core.config import settings
from app.core import tenant_context
from app.core.redis_keys import AdminKeys
from app.core.response import ApiException, ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.libs import utc_now
from app.log import get_logger
from app.modules.system import config_service, sys_ui_pref_service, user_service
from app.modules.system.user_dto import (
    ChangeStatusDto,
    ResetPwdDto,
    UpdatePaginationPrefDto,
    UpdateSelfDto,
    UpdateSelfPwdDto,
    UserSaveDto,
)

logger = get_logger("UserRouter")

# 用户导入模板表头 -> dto 字段映射（中文表头映回字段名，对齐导出/模板列）
_IMPORT_HEADER_MAP = {
    "用户账号": "userName",
    "用户昵称": "nickName",
    "手机号码": "phonenumber",
    "密码": "password",
    "帐号状态": "status",
}

router = APIRouter()


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 UserInfoPipe）
async def _oper_name(user: dict) -> str:
    return await redis.get(AdminKeys.name(user["userId"])) or ""


# 解析分页挡位配置 JSON（pagination_page_sizes_admin），格式非法返回 None 由前端兜底（对齐 parsePageSizes）
def _parse_page_sizes(config_value: str) -> list[int] | None:
    import json

    try:
        parsed = json.loads(config_value)
    except Exception:
        logger.exception("分页挡位配置解析失败")
        return None
    if isinstance(parsed, list) and len(parsed) > 0 and all(isinstance(x, int) and x > 0 for x in parsed):
        return parsed
    return None


# 分页查询用户列表（params 日期范围走括号查询参数）；data_scope 按目标用户过滤(dept/sys_user 别名)
@router.get("/system/user/list", dependencies=[Depends(require_perm("system:user:query"))])
async def list_user(
    db: AsyncSession = Depends(get_db),
    scope_sql: str = Depends(data_scope("dept", "sys_user")),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    userName: Optional[str] = None,
    phonenumber: Optional[str] = None,
    status: Optional[str] = None,
    deptId: Optional[int] = None,
    beginTime: Optional[str] = Query(None, alias="params[beginTime]"),
    endTime: Optional[str] = Query(None, alias="params[endTime]"),
):
    query = {
        "pageNum": pageNum, "pageSize": pageSize, "userName": userName,
        "phonenumber": phonenumber, "status": status, "deptId": deptId,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, total = await user_service.list_user(db, query, scope_sql)
    return ok_page(rows, total)


# 新增用户取选项（返回 posts + roles 供表单）
@router.get("/system/user", dependencies=[Depends(require_perm("system:user:add", "system:user:edit"))])
async def get_post_and_role(db: AsyncSession = Depends(get_db)):
    from app.modules.system import post_service

    posts, _ = await post_service.list_post(db, {})
    roles = await user_service.list_all_roles(db)
    return ok({"posts": posts, "roles": roles})


# 当前用户资料（含 postGroup/roleGroup 顿号拼接）
@router.get("/system/user/profile")
async def profile(user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    with tenant_context.ignore():
        data = await user_service.user_all_info(db, user["userId"])
    post_group = "、".join(item["postName"] for item in data["posts"]) if data else ""
    role_group = "、".join(item["roleName"] for item in data["roles"]) if data else ""
    return ok({"user": data, "postGroup": post_group, "roleGroup": role_group})


# 改本人资料
@router.put("/system/user/profile", dependencies=[Depends(oper_log("个人信息", "3")), Depends(repeat_submit())])
async def update_profile(body: UpdateSelfDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await user_service.update_profile(db, user["userId"], body.model_dump())
    return ok()


# 改本人密码（md5(old+salt) 校验，改版本强制重登）
@router.put("/system/user/profile/updatePwd", dependencies=[Depends(oper_log("个人信息", "3")), Depends(repeat_submit())])
async def update_self_pwd(
    body: UpdateSelfPwdDto,
    user: dict = Depends(get_current_user),
    db: AsyncSession = Depends(get_db),
):
    await user_service.update_self_pwd(db, user["userId"], body.oldPassword, body.newPassword)
    return ok()


# 上传头像（multipart 字段名 avatarfile，对齐 NestJS FileInterceptor('avatarfile')）
# 存 upload_path 后把文件名写入当前用户 avatar 字段，返回 {imgUrl, avatar}
@router.post("/system/user/profile/avatar", dependencies=[Depends(repeat_submit())])
async def avatar(
    avatarfile: UploadFile = File(...),
    user: dict = Depends(get_current_user),
    db: AsyncSession = Depends(get_db),
):
    content = await avatarfile.read()
    ext = os.path.splitext(avatarfile.filename or "")[1]
    if not ext:
        subtype = (avatarfile.content_type or "").split(";", 1)[0].split("/", 1)[-1].strip()
        subtype = {"jpeg": "jpg", "svg+xml": "svg", "plain": "txt", "octet-stream": "bin"}.get(subtype, subtype)
        ext = f".{subtype}" if subtype else ""
    # 与通用上传/NestJS 权威保持一致：使用同一日期目录口径
    date_dir = utc_now().strftime("%Y-%m-%d")
    file_base = f"{uuid4().hex}{ext}"
    full_path = os.path.join(settings.upload_path, date_dir, file_base)
    os.makedirs(os.path.dirname(full_path), exist_ok=True)
    with open(full_path, "wb") as fp:
        fp.write(content)
    url = f"/upload/{date_dir}/{file_base}"
    await user_service.update_profile(db, user["userId"], {"avatar": url})
    return ok({"imgUrl": url, "avatar": url})


# 取个人分页偏好（挡位配置 + 该用户各位置 pageSize 映射，对齐 NestJS paginationPref）
@router.get("/system/user/pref/pagination")
async def pagination_pref(user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    config_value = await config_service.lazy_find_by_config_key(db, "pagination_page_sizes_admin")
    pagination = await sys_ui_pref_service.get_pagination(db, user["userId"])
    return ok({"pageSizes": _parse_page_sizes(config_value), "pagination": pagination})


# 保存个人某位置 pageSize（读-改-写整张 JSON 映射，对齐 NestJS updatePaginationPref）
@router.put("/system/user/pref/pagination")
async def update_pagination_pref(body: UpdatePaginationPrefDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await sys_ui_pref_service.set_pagination(db, user["userId"], body.key, body.size)
    return ok()


# 导出用户为 xlsx（不分页取全量；列对齐 NestJS User @Excel；状态 0=正常 1=停用）
# 前端 download() 走 application/x-www-form-urlencoded 体，过滤项用 Form 读取（与 NestJS @Body 等价；query 参数读不到体内数据会丢过滤）
@router.post("/system/user/export", dependencies=[Depends(require_perm("system:user:export")), Depends(oper_log("用户管理", "6")), Depends(repeat_submit())])
async def export(
    db: AsyncSession = Depends(get_db),
    scope_sql: str = Depends(data_scope("dept", "sys_user")),
    userName: Optional[str] = Form(None),
    phonenumber: Optional[str] = Form(None),
    status: Optional[str] = Form(None),
    deptId: Optional[int] = Form(None),
    beginTime: Optional[str] = Form(None, alias="params[beginTime]"),
    endTime: Optional[str] = Form(None, alias="params[endTime]"),
):
    query = {
        "userName": userName, "phonenumber": phonenumber, "status": status, "deptId": deptId,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    # 导出同样受数据范围限制，避免泄露权限外用户（对齐 NestJS @DataScope）
    rows, _ = await user_service.list_user(db, query, scope_sql)
    excel_headers = ["用户Id", "用户账号", "用户昵称", "手机号码", "帐号状态"]
    data = [
        [r["userId"], r["userName"], r["nickName"], r["phonenumber"], "正常" if r["status"] == "0" else "停用"]
        for r in rows
    ]
    return xlsx_response(build_xlsx(excel_headers, data), "user.xlsx")


# 下载导入模板 xlsx（首行表头对齐导入字段：用户账号/用户昵称/手机号码/密码/帐号状态）
# 对齐 NestJS：importTemplate 无权限守卫（仅登录即可，@Keep 不包壳）
@router.post("/system/user/importTemplate", dependencies=[Depends(repeat_submit())])
async def import_template(_user: dict = Depends(get_current_user)):
    excel_headers = list(_IMPORT_HEADER_MAP.keys())
    return xlsx_response(build_xlsx(excel_headers, []), "user_import_template.xlsx")


# 用户导入：解析上传 xlsx（首行中文表头映射回字段），批量建用户（单事务，复用 insert_users）
@router.post("/system/user/importData", dependencies=[Depends(require_perm("system:user:import")), Depends(repeat_submit())])
async def import_data(
    file: UploadFile = File(...),
    user: dict = Depends(require_perm("system:user:import")),
    db: AsyncSession = Depends(get_db),
):
    content = await file.read()
    raw_rows = parse_xlsx(content)
    if not raw_rows:
        raise ApiException("导入文件为空或格式错误")
    rows = []
    for raw in raw_rows:
        item = {}
        for header, field in _IMPORT_HEADER_MAP.items():
            value = raw.get(header)
            if field == "status":
                value = "1" if value == "停用" else "0"
            elif value is not None:
                value = str(value).strip()
            item[field] = value
        rows.append(item)
    inserted = await user_service.insert_users(db, rows, await _oper_name(user))
    return ok(msg=f"成功导入 {inserted} 条")


# 查询用户被分配的角色和角色列表（{user, roles}）
@router.get("/system/user/authRole/{userId}", dependencies=[Depends(require_perm("system:user:edit"))])
async def auth_role(userId: int, db: AsyncSession = Depends(get_db)):
    return ok(await user_service.auth_role(db, userId))


# 给用户分配角色（roleIds 逗号分隔，重建 user_roles_role）
@router.put("/system/user/authRole", dependencies=[Depends(oper_log("用户管理", "5")), Depends(repeat_submit())])
async def update_auth_role(
    db: AsyncSession = Depends(get_db),
    user: dict = Depends(require_perm("system:user:edit")),
    userId: int = Query(...),
    roleIds: str = Query(...),
):
    role_id_arr = [int(x) for x in roleIds.split(",") if x]
    await user_service.update_auth_role(db, userId, role_id_arr, await _oper_name(user))
    return ok()


# 通过 id 查询用户详情（+ posts/roles + postIds/roleIds + 下拉 posts/roles）
@router.get("/system/user/{userId}", dependencies=[Depends(require_perm("system:user:query"))])
async def one(userId: int, db: AsyncSession = Depends(get_db), scope_sql: str = Depends(data_scope("dept", "sys_user"))):
    from app.modules.system import post_service

    posts, _ = await post_service.list_post(db, {})
    roles = await user_service.list_all_roles(db)
    user = await user_service.user_all_info(db, userId, scope_sql)
    return ok({
        "user": user,
        "postIds": user["postIds"] if user else [],
        "roleIds": user["roleIds"] if user else [],
        "posts": posts,
        "roles": roles,
    })


# 新增用户（password=bcrypt，tenant=当前租户；关联 dept/posts/roles）
@router.post("/system/user", dependencies=[Depends(oper_log("用户管理", "2")), Depends(repeat_submit())])
async def add(body: UserSaveDto, user: dict = Depends(require_perm("system:user:add")), db: AsyncSession = Depends(get_db)):
    exist = await user_service.find_one_by_username_state(db, body.userName)
    if exist:
        raise ApiException("该用户名已存在，请更换")
    await user_service.add_user(db, body.model_dump(), await _oper_name(user))
    return ok()


# 编辑用户（按 id+租户定位，重建关联）
@router.put("/system/user", dependencies=[Depends(oper_log("用户管理", "3")), Depends(repeat_submit())])
async def update(body: UserSaveDto, user: dict = Depends(require_perm("system:user:edit")), db: AsyncSession = Depends(get_db)):
    exist = await user_service.find_one_by_username_state(db, body.userName)
    if not exist:
        raise ApiException("该用户不存在")
    await user_service.update_user(db, body.model_dump(), await _oper_name(user))
    return ok()


# 删除用户（userIds 逗号分隔，del_flag 逻辑删，tenant 内）
@router.delete("/system/user/{userIds}", dependencies=[Depends(require_perm("system:user:remove")), Depends(oper_log("用户管理", "4"))])
async def delete(userIds: str, user: dict = Depends(require_perm("system:user:remove")), db: AsyncSession = Depends(get_db)):
    ids = [int(x) for x in userIds.split(",") if x]
    await user_service.remove(db, ids, await _oper_name(user))
    return ok()


# 重置密码（salt 重置，改版本强制重登）
@router.put("/system/user/resetPwd", dependencies=[Depends(require_perm("system:user:resetPwd")), Depends(oper_log("用户管理", "3")), Depends(repeat_submit())])
async def reset_pwd(body: ResetPwdDto, user: dict = Depends(require_perm("system:user:resetPwd")), db: AsyncSession = Depends(get_db)):
    await user_service.reset_pwd(db, body.userId, body.password, await _oper_name(user))
    return ok()


# 更改用户状态
@router.put("/system/user/changeStatus", dependencies=[Depends(oper_log("用户管理", "3")), Depends(repeat_submit())])
async def change_status(body: ChangeStatusDto, user: dict = Depends(require_perm("system:user:edit")), db: AsyncSession = Depends(get_db)):
    await user_service.change_status(db, body.userId, body.status, await _oper_name(user))
    return ok()
