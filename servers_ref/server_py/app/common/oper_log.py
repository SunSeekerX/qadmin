# 操作日志依赖工厂：标记本路由需记录操作日志（对齐 NestJS @Log({title,businessType,...})）
# 仅把元数据暂存到 request.state，真正落库在 RequestLogMiddleware 响应后统一做
from fastapi import Request


def oper_log(title: str, business_type: str, save_request: bool = True, save_response: bool = False):
    async def _dep(request: Request) -> None:
        request.state.oper_log = {
            "title": title,
            "businessType": business_type,
            "saveRequest": save_request,
            "saveResponse": save_response,
        }

    return _dep
