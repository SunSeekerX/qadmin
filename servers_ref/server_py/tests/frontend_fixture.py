"""Loopback-only native collector fixture for the multi-runtime isolated-store runner."""

import os
import sys
from contextlib import asynccontextmanager
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

if not os.environ.get("DB_DATABASE", "").startswith("frontend_fixture_") or os.environ.get("DB_HOST") != "127.0.0.1":
    raise RuntimeError("Fixture requires task-owned frontend_fixture_* loopback stores")
for key, value in {
    "APP_ENV": "frontend_fixture",
    "SERVER_PORT": "0",
    "API_GLOBAL_PREFIX": "/api-py",
    "IS_OPEN_DOC": "false",
    "IS_DEMO_ENV": "false",
    "TENANT_ENABLE": "true",
    "TOKEN_PERIOD": "3600",
    "JWT_SECRET": "frontend-fixture-not-production",
    "DB_POOL_SIZE": "2",
    "DB_MAX_OVERFLOW": "1",
    "DB_ECHO": "false",
    "UPLOAD_PATH": ".agent_tmp/uploads",
}.items():
    os.environ.setdefault(key, value)
import uvicorn
from fastapi import FastAPI, Request
from fastapi.responses import JSONResponse

from app.common.deps import get_current_user
from app.core.redis_keys import AdminKeys
from app.core.response import ApiException, ClickHouseUnavailable
from app.db.session import engine
from app.infra import clickhouse
from app.infra.redis import redis
from app.modules.monitor import frontend_router


@asynccontextmanager
async def lifespan(_app):
    await clickhouse.start()
    await frontend_router.service.start()
    for user in (42, 43, 44, 45):
        await redis.set(AdminKeys.role_keys(user), '["observer"]' if user == 43 else '["admin"]')
    yield
    await frontend_router.service.stop()
    await clickhouse.stop()
    await engine.dispose()
    await redis.aclose()


app = FastAPI(lifespan=lifespan)
app.include_router(frontend_router.router)
app.add_middleware(frontend_router.FrontendCollectorMiddleware, prefix="")


async def fixture_user(request: Request):
    token = request.headers.get("authorization", "").removeprefix("Bearer ")
    user = {"fixture-admin": 42, "fixture-read": 43, "fixture-none": 44, "fixture-tenant": 45}.get(token)
    if not user:
        raise ApiException("Missing fixture identity", 401)
    return {"userId": user, "tenantId": 9 if user == 45 else 0}


app.dependency_overrides[get_current_user] = fixture_user


@app.exception_handler(ApiException)
async def api_error(_request, e):
    return JSONResponse(
        {"code": e.code, "msg": e.msg}, status_code=e.code if e.code in (400, 401, 403, 413, 415, 429) else 500
    )


@app.exception_handler(ClickHouseUnavailable)
async def ch_error(_request, e):
    return JSONResponse({"code": 503, "msg": e.msg}, status_code=503)


@app.get("/fixture/ready")
async def ready():
    return {"code": 200, "data": True}


@app.post("/fixture/maintain")
async def maintain():
    await frontend_router.service.maintain()
    return {"code": 200, "data": True}


if __name__ == "__main__":
    uvicorn.run(
        app, host="127.0.0.1", port=int(os.environ["FRONTEND_FIXTURE_PORT"]), log_level="warning", access_log=False
    )
