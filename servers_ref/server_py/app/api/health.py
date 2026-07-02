# 健康检查（对齐 Go router.go：根路径与前缀根各一个）
from fastapi import APIRouter

from app.libs import utc_now

router = APIRouter()


def _server_time() -> str:
    return utc_now().strftime("%Y-%m-%dT%H:%M:%S.") + f"{utc_now().microsecond // 1000:03d}Z"


# 前缀根健康检查（对齐 Go /api/ 的嵌套结构）
@router.get("/")
async def health_prefix():
    inner = {"code": 200, "msg": "Ok", "data": {"serverTime": _server_time()}}
    return {"code": 200, "msg": "Ok", "data": inner}
