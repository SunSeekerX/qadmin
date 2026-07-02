# 统一响应封装：严格对齐 NestJS AjaxResult —— data 一律嵌套在 data 字段下（非平铺）
# NestJS ReponseTransformInterceptor 对所有非 @Keep 返回走 AjaxResult.success(data)，即 {code,msg,data}
# 活体验证(2026-07-01)：login→{data:{token}}、getInfo→{data:{user,roles,permissions}}、list→{data:{rows,total}} 均嵌套
from typing import Any


# 包裹：{code,msg,data}（对齐 NestJS AjaxResult.success）；data=None 时省略 data 字段
def ok(data: Any = None, msg: str = "Ok") -> dict:
    result = {"code": 200, "msg": msg}
    if data is not None:
        result["data"] = data
    return result


# 包裹：{code,msg,data}（语义同 ok，保留供显式表达"包裹一层"的调用点）
def ok_data(data: Any, msg: str = "Ok") -> dict:
    return {"code": 200, "msg": msg, "data": data}


# 分页：{code,msg,data:{rows,total}}（对齐 NestJS AjaxResult.success(PaginatedDto)）
def ok_page(rows: Any, total: int) -> dict:
    return {"code": 200, "msg": "Ok", "data": {"rows": rows, "total": total}}


def fail(msg: str, code: int = 500) -> dict:
    return {"code": code, "msg": msg}


# 业务异常：对齐 NestJS ApiException —— 401 走 HTTP200/body code401；其余默认 HTTP200/code500；显式 403/400 走对应 HTTP
# err_code = 对外语义错误码（语言无关，序列化到信封 errCode 字段，客户端可 key off 它）；仅 bizError 抛出时带，统一注册见 app/common/i18n.py
class ApiException(Exception):
    def __init__(self, msg: str, code: int = 500, err_code: str | None = None):
        self.msg = msg
        self.code = code
        self.err_code = err_code
        super().__init__(msg)


# 由 errCode 推 HTTP 状态码（对齐 NestJS types.ts ApiException 构造）
def api_exception_http_status(code: int) -> int:
    if code in (200, 401, 500):
        return 200
    return code


# ClickHouse(统计/分析)不可用：查询失败/超时/未就绪抛出。非 ApiException，由 main 映射为真实 HTTP 503，
# 让监控/上游代理/缓存按状态码识别失败，不伪装成 HTTP 200/空/0（对齐 NestJS ClickHouseUnavailableException）
class ClickHouseUnavailable(Exception):
    def __init__(self, msg: str = "统计数据暂不可用，请稍后重试"):
        self.msg = msg
        super().__init__(msg)
