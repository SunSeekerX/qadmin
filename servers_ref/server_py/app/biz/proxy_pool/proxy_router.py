# 代理池路由（对齐 NestJS ProxyPoolController，路径相对 /proxy）
# 路由声明顺序严格对齐 NestJS：固定路径（health-check/stress-test/config/group/stats/tls-profiles/batch-check）
#   必须在 /{id} 参数路由之前，否则 {id} 会吞掉固定路径
# 权限：biz:proxy:add/edit/remove（list/详情/统计仅需登录，对齐 NestJS 无 @RequiresPermissions 的读端点）
# 响应契约：列表/详情/增删改用 ok_data 包（res.data.*），SSE 用 StreamingResponse 跳过统一包装
from fastapi import APIRouter, Depends, Query
from fastapi.responses import StreamingResponse
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, require_perm
from app.core.response import ApiException, ok_data
from app.db.session import get_db

from app.biz.proxy_pool import proxy_health, proxy_service, proxy_stats_ch, proxy_stress, proxy_tls
from app.biz.proxy_pool.proxy_dto import (
    BatchCheckDto,
    BatchCreateProxyDto,
    CreateProxyDto,
    CreateProxyGroupDto,
    CreateTlsFingerprintProfileDto,
    ProxiesGroupsDto,
    SetProxyGroupsDto,
    StressTestRequestDto,
    TestTlsFingerprintProfileDto,
    UpdateHealthCheckConfigDto,
    UpdateProxyDto,
    UpdateProxyGroupDto,
    UpdateTlsFingerprintProfileDto,
    TransportConfigDto,
)

router = APIRouter()


# ========== 页面初始化 / 路由表状态 / 列表 ==========


@router.get("/proxy/init", dependencies=[Depends(get_current_user)])
async def init(db: AsyncSession = Depends(get_db)):
    health_config = await proxy_health.get_config(db)
    return ok_data(await proxy_service.get_init_data(db, health_config))


@router.get("/proxy/route-stats", dependencies=[Depends(get_current_user)])
async def route_stats(db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_service.get_route_stats(db))


@router.get("/proxy/list", dependencies=[Depends(get_current_user)])
async def list_proxies(
    db: AsyncSession = Depends(get_db),
    pageNum: int | None = Query(default=None),
    pageSize: int | None = Query(default=None),
    name: str | None = Query(default=None),
    status: int | None = Query(default=None),
    isHealthy: int | None = Query(default=None),
    groupId: int | None = Query(default=None),
):
    rows, total = await proxy_service.find_all(db, name, status, isHealthy, pageNum, pageSize)
    return ok_data({"rows": rows, "total": total})


@router.delete("/proxy/batch/{ids}", dependencies=[Depends(require_perm("biz:proxy:remove"))])
async def delete_many(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await proxy_service.delete_many(db, id_list)
    return ok_data({"message": f"已删除 {len(id_list)} 个代理"})


# ========== 健康检查（固定路径在 /{id} 前）==========


@router.post("/proxy/health-check/all", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def health_check_all(db: AsyncSession = Depends(get_db)):
    started = await proxy_health.try_manual_check_all(db)
    return ok_data({"started": started, "message": "健康检查完成" if started else "已有健康检查在进行中，请稍后重试"})


# ========== 压测（固定路径，必须在 /{id} 前）==========


@router.post("/proxy/stress-test", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def stress_test_start(body: StressTestRequestDto, db: AsyncSession = Depends(get_db)):
    try:
        return ok_data(await proxy_stress.start_task(db, body.model_dump()))
    except (ValueError, RuntimeError) as e:
        raise ApiException(str(e))


# SSE 实时进度（ticket 鉴权，无需 JWT；StreamingResponse 跳过统一包装）
@router.get("/proxy/stress-test/stream/{taskId}")
async def stress_test_stream(taskId: str, ticket: str = Query(default="")):
    headers = {"Cache-Control": "no-cache", "Connection": "keep-alive", "X-Accel-Buffering": "no"}
    return StreamingResponse(proxy_stress.stream_sse(taskId, ticket), media_type="text/event-stream", headers=headers)


@router.post("/proxy/stress-test/stop/{taskId}", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def stress_test_stop(taskId: str):
    err = await proxy_stress.stop_task(taskId)
    if err:
        raise ApiException(err)
    return ok_data({"message": "已停止"})


@router.get("/proxy/stress-test/tasks", dependencies=[Depends(get_current_user)])
async def stress_test_tasks():
    return ok_data(await proxy_stress.list_tasks())


@router.get("/proxy/stress-test/targets", dependencies=[Depends(get_current_user)])
async def stress_test_targets():
    return ok_data(proxy_stress.get_preset_targets())


# ========== 配置管理（固定路径，必须在 /{id} 前）==========


@router.get("/proxy/config/health-check", dependencies=[Depends(get_current_user)])
async def get_health_check_config(db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_health.get_config(db))


@router.put("/proxy/config/health-check", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def update_health_check_config(body: UpdateHealthCheckConfigDto, db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_health.update_config(db, body.model_dump()))


@router.get("/proxy/config/transport", dependencies=[Depends(get_current_user)])
async def get_transport_config(db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_service.get_transport_config(db))


@router.put("/proxy/config/transport", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def update_transport_config(body: TransportConfigDto, db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_service.update_transport_config(db, body.model_dump()))


# ========== 分组管理（固定路径，必须在 /{id} 前）==========


@router.get("/proxy/group/list", dependencies=[Depends(get_current_user)])
async def list_groups(db: AsyncSession = Depends(get_db)):
    return ok_data({"rows": await proxy_service.find_all_groups(db)})


@router.post("/proxy/group", dependencies=[Depends(require_perm("biz:proxy:add"))])
async def create_group(body: CreateProxyGroupDto, db: AsyncSession = Depends(get_db)):
    result = await proxy_service.create_group(db, body.model_dump())
    return ok_data({"id": result["id"], "message": "创建成功"})


@router.put("/proxy/group/{id}", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def update_group(id: int, body: UpdateProxyGroupDto, db: AsyncSession = Depends(get_db)):
    await proxy_service.update_group(db, id, body.model_dump())
    return ok_data({"message": "更新成功"})


@router.delete("/proxy/group/{id}", dependencies=[Depends(require_perm("biz:proxy:remove"))])
async def delete_group(id: int, db: AsyncSession = Depends(get_db)):
    await proxy_service.delete_group(db, id)
    return ok_data({"message": "删除成功"})


@router.post("/proxy/groups/batch", dependencies=[Depends(get_current_user)])
async def get_proxies_groups(body: ProxiesGroupsDto, db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_service.get_proxies_group_ids(db, body.proxyIds))


# ========== ClickHouse 统计（固定路径，必须在 /{id} 前；py 优雅降级）==========


@router.get("/proxy/stats/dashboard", dependencies=[Depends(get_current_user)])
async def get_dashboard(timeRange: str = Query(default="1h")):
    return ok_data(await proxy_stats_ch.query_dashboard(timeRange))


@router.get("/proxy/stats/switch-logs", dependencies=[Depends(get_current_user)])
async def get_switch_logs(
    pageNum: int | None = Query(default=None),
    pageSize: int | None = Query(default=None),
    proxyId: int | None = Query(default=None),
    switchSource: str | None = Query(default=None),
    contextKey: str | None = Query(default=None),
):
    return ok_data(await proxy_stats_ch.query_switch_logs({"proxyId": proxyId, "switchSource": switchSource, "contextKey": contextKey, "limit": pageSize or 50, "offset": ((pageNum or 1) - 1) * (pageSize or 50)}))


# ========== TLS 指纹配置（固定路径，必须在 /{id} 前）==========


@router.get("/proxy/tls-profiles/list", dependencies=[Depends(get_current_user)])
async def list_tls_profiles(db: AsyncSession = Depends(get_db)):
    return ok_data({"rows": await proxy_tls.find_all(db)})


@router.post("/proxy/tls-profiles", dependencies=[Depends(require_perm("biz:proxy:add"))])
async def create_tls_profile(body: CreateTlsFingerprintProfileDto, db: AsyncSession = Depends(get_db)):
    result = await proxy_tls.create(db, body.model_dump())
    return ok_data({"id": result["id"], "message": "创建成功"})


@router.post("/proxy/tls-profiles/test", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def test_tls_profile(body: TestTlsFingerprintProfileDto, db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_tls.test_profile(db, body.host, body.port or 443, body.profileId))


@router.get("/proxy/tls-profiles/{id}", dependencies=[Depends(get_current_user)])
async def get_tls_profile(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_tls.find_by_id(db, id))


@router.put("/proxy/tls-profiles/{id}", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def update_tls_profile(id: int, body: UpdateTlsFingerprintProfileDto, db: AsyncSession = Depends(get_db)):
    await proxy_tls.update(db, id, body.model_dump())
    return ok_data({"message": "更新成功"})


@router.delete("/proxy/tls-profiles/{id}", dependencies=[Depends(require_perm("biz:proxy:remove"))])
async def delete_tls_profile(id: int, db: AsyncSession = Depends(get_db)):
    try:
        await proxy_tls.remove(db, id)
    except ValueError as e:
        raise ApiException(str(e))
    return ok_data({"message": "删除成功"})


# ========== 批量检查 URL（固定路径，必须在 /{id} 前）==========


@router.post("/proxy/batch-check", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def batch_check_urls(body: BatchCheckDto):
    if not body.urls:
        return ok_data({"results": [], "truncated": False, "total": 0, "checked": 0})
    truncated = len(body.urls) > 100
    urls = body.urls[:100]
    results = await proxy_health.check_proxy_urls(urls)
    return ok_data({"results": results, "truncated": truncated, "total": len(body.urls), "checked": len(urls)})


# ========== /{id} 参数路由（必须放在所有固定路径之后）==========


@router.get("/proxy/{id}", dependencies=[Depends(get_current_user)])
async def get_by_id(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_service.find_by_id(db, id))


@router.get("/proxy/{id}/context-stats", dependencies=[Depends(get_current_user)])
async def get_context_stats(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_service.get_proxy_context_stats(db, id))


@router.post("/proxy", dependencies=[Depends(require_perm("biz:proxy:add"))])
async def create_proxy(body: CreateProxyDto, db: AsyncSession = Depends(get_db)):
    result = await proxy_service.create(db, body.model_dump())
    return ok_data({"id": result["id"], "message": "创建成功"})


@router.post("/proxy/batch", dependencies=[Depends(require_perm("biz:proxy:add"))])
async def create_many(body: BatchCreateProxyDto, db: AsyncSession = Depends(get_db)):
    result = await proxy_service.create_many(db, [i.model_dump() for i in body.items])
    msg = f"已创建 {result['created']} 个，失败 {result['failed']} 个" if result["failed"] else f"已创建 {result['created']} 个代理"
    return ok_data({"message": msg, **result})


@router.put("/proxy/{id}", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def update_proxy(id: int, body: UpdateProxyDto, db: AsyncSession = Depends(get_db)):
    await proxy_service.update(db, id, body.model_dump())
    return ok_data({"message": "更新成功"})


@router.delete("/proxy/{id}", dependencies=[Depends(require_perm("biz:proxy:remove"))])
async def delete_proxy(id: int, db: AsyncSession = Depends(get_db)):
    await proxy_service.delete_one(db, id)
    return ok_data({"message": "删除成功"})


@router.post("/proxy/{id}/health-check", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def health_check(id: int, db: AsyncSession = Depends(get_db)):
    try:
        return ok_data(await proxy_health.check_proxy_by_id(db, id))
    except ValueError as e:
        raise ApiException(str(e))


@router.post("/proxy/{id}/quality-check", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def quality_check(id: int, db: AsyncSession = Depends(get_db)):
    try:
        return ok_data(await proxy_health.check_proxy_quality(db, id))
    except ValueError as e:
        raise ApiException(str(e))


@router.get("/proxy/{id}/health-history", dependencies=[Depends(get_current_user)])
async def get_health_history(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await proxy_health.get_health_history(db, id))


@router.delete("/proxy/{id}/health-history", dependencies=[Depends(require_perm("biz:proxy:remove"))])
async def clear_health_history(id: int, db: AsyncSession = Depends(get_db)):
    await proxy_health.clear_health_history(db, id)
    return ok_data({"message": "已清除"})


@router.get("/proxy/{id}/groups", dependencies=[Depends(get_current_user)])
async def get_proxy_groups(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data({"groupIds": await proxy_service.get_proxy_group_ids(db, id)})


@router.put("/proxy/{id}/groups", dependencies=[Depends(require_perm("biz:proxy:edit"))])
async def set_proxy_groups(id: int, body: SetProxyGroupsDto, db: AsyncSession = Depends(get_db)):
    try:
        await proxy_service.set_proxy_groups(db, id, body.groupIds)
    except ValueError as e:
        raise ApiException(str(e))
    return ok_data({"message": "设置成功"})


@router.get("/proxy/{id}/latency-trend", dependencies=[Depends(get_current_user)])
async def get_latency_trend(id: int, timeRange: str = Query(default="1h"), contextKey: str | None = Query(default=None)):
    return ok_data(await proxy_stats_ch.query_latency_trend(id, timeRange, contextKey))


@router.get("/proxy/{id}/context-history", dependencies=[Depends(get_current_user)])
async def get_context_history(id: int, timeRange: str = Query(default="1h")):
    return ok_data(await proxy_stats_ch.query_context_history(id, timeRange))
