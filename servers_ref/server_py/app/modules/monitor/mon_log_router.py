# 系统监控-日志域路由（绝对路径 /monitor/operlog、/monitor/logininfor）
# 路由顺序：clean/unlock/export 等静态段必须声明在 /{operLogIds}、/{logininforIds} 动态段之前
# 端点全集/HTTP/权限照 server_go/internal/base/routes.go monitor 段；响应壳照 NestJS（列表 ok_page）
from typing import Optional

from fastapi import APIRouter, Depends, Form, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import repeat_submit, require_perm
from app.common.excel import build_xlsx, xlsx_response
from app.common.oper_log import oper_log
from app.core.response import ok, ok_page
from app.db.session import get_db
from app.libs import format_biz_time
from app.modules.monitor import mon_log_service

router = APIRouter()


# ========== 操作日志 ==========


# 分页查询操作日志（title/operName 模糊，businessType/status 精确，params 日期范围）
@router.get("/monitor/operlog/list", dependencies=[Depends(require_perm("monitor:operlog:query"))])
async def oper_log_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    title: Optional[str] = None,
    operName: Optional[str] = None,
    businessType: Optional[str] = None,
    status: Optional[str] = None,
    beginTime: Optional[str] = Query(None, alias="params[beginTime]"),
    endTime: Optional[str] = Query(None, alias="params[endTime]"),
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "title": title,
        "operName": operName,
        "businessType": businessType,
        "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, total = await mon_log_service.list_oper_log(db, query)
    return ok_page(rows, total)


# 导出操作日志为 xlsx（不分页取全量；状态 0=成功 1=失败，operTime DESC）
# 前端 download() 走 form-urlencoded 体，过滤项用 Form 读取（与 NestJS @Body 等价）
@router.post("/monitor/operlog/export", dependencies=[Depends(require_perm("monitor:operlog:export")), Depends(oper_log("操作日志", "6")), Depends(repeat_submit())])
async def oper_log_export(
    db: AsyncSession = Depends(get_db),
    title: Optional[str] = Form(None),
    operName: Optional[str] = Form(None),
    businessType: Optional[str] = Form(None),
    status: Optional[str] = Form(None),
    beginTime: Optional[str] = Form(None, alias="params[beginTime]"),
    endTime: Optional[str] = Form(None, alias="params[endTime]"),
):
    query = {
        "title": title, "operName": operName, "businessType": businessType, "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows = await mon_log_service.list_oper_log_for_export(db, query)
    excel_headers = ["日志编号", "系统模块", "操作人员", "主机", "操作状态", "操作时间"]
    data = [
        [
            r["operId"], r["title"], r["operName"], r["operIp"],
            "成功" if r["status"] == "0" else "失败",
            format_biz_time(r["operTime"]) if r["operTime"] else "",
        ]
        for r in rows
    ]
    return xlsx_response(build_xlsx(excel_headers, data), "operlog.xlsx")


# 清空操作日志（静态段，声明在 /{operLogIds} 之前）
@router.delete("/monitor/operlog/clean", dependencies=[Depends(require_perm("monitor:operlog:remove")), Depends(oper_log("操作日志", "9"))])
async def oper_log_clean(db: AsyncSession = Depends(get_db)):
    await mon_log_service.clean_oper_log(db)
    return ok()


# 删除操作日志（operLogIds 逗号分隔）
@router.delete("/monitor/operlog/{operLogIds}", dependencies=[Depends(require_perm("monitor:operlog:remove")), Depends(oper_log("操作日志", "4"))])
async def oper_log_delete(operLogIds: str, db: AsyncSession = Depends(get_db)):
    ids = [int(x) for x in operLogIds.split(",") if x]
    await mon_log_service.delete_oper_log(db, ids)
    return ok()


# ========== 登录日志 ==========


# 分页查询登录日志（ipaddr/userName 模糊，status 精确，params 日期范围）
@router.get("/monitor/logininfor/list", dependencies=[Depends(require_perm("monitor:logininfor:query"))])
async def login_infor_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    ipaddr: Optional[str] = None,
    userName: Optional[str] = None,
    status: Optional[str] = None,
    beginTime: Optional[str] = Query(None, alias="params[beginTime]"),
    endTime: Optional[str] = Query(None, alias="params[endTime]"),
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "ipaddr": ipaddr,
        "userName": userName,
        "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, total = await mon_log_service.list_login_infor(db, query)
    return ok_page(rows, total)


# 导出登录日志为 xlsx（不分页取全量；列对齐 NestJS Logininfor @Excel；状态 0=成功 1=失败）
# 前端 download() 走 form-urlencoded 体，过滤项用 Form 读取（与 NestJS @Body 等价）
@router.post("/monitor/logininfor/export", dependencies=[Depends(require_perm("monitor:logininfor:export")), Depends(oper_log("登录日志", "6")), Depends(repeat_submit())])
async def login_infor_export(
    db: AsyncSession = Depends(get_db),
    ipaddr: Optional[str] = Form(None),
    userName: Optional[str] = Form(None),
    status: Optional[str] = Form(None),
    beginTime: Optional[str] = Form(None, alias="params[beginTime]"),
    endTime: Optional[str] = Form(None, alias="params[endTime]"),
):
    query = {
        "ipaddr": ipaddr, "userName": userName, "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows = await mon_log_service.list_login_infor_for_export(db, query)
    excel_headers = ["访问编号", "用户账号", "登录IP地址", "登录地点", "浏览器类型", "操作系统", "登录状态", "操作信息", "登录时间"]
    data = [
        [
            r["infoId"], r["userName"], r["ipaddr"], r["loginLocation"], r["browser"], r["os"],
            "成功" if r["status"] == "0" else "失败", r["msg"],
            format_biz_time(r["loginTime"]) if r["loginTime"] else "",
        ]
        for r in rows
    ]
    return xlsx_response(build_xlsx(excel_headers, data), "logininfor.xlsx")


# 清空登录日志（静态段，声明在 /{logininforIds} 之前）
@router.delete("/monitor/logininfor/clean", dependencies=[Depends(require_perm("monitor:logininfor:remove")), Depends(oper_log("登录日志", "9"))])
async def login_infor_clean(db: AsyncSession = Depends(get_db)):
    await mon_log_service.clean_login_infor(db)
    return ok()


# 删除登录日志（logininforIds 逗号分隔）
@router.delete("/monitor/logininfor/{logininforIds}", dependencies=[Depends(require_perm("monitor:logininfor:remove")), Depends(oper_log("登录日志", "4"))])
async def login_infor_delete(logininforIds: str, db: AsyncSession = Depends(get_db)):
    ids = [int(x) for x in logininforIds.split(",") if x]
    await mon_log_service.delete_login_infor(db, ids)
    return ok()
