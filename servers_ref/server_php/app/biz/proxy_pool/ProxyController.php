<?php

namespace app\biz\proxy_pool;

use support\Response;
use Workerman\Timer;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\RedisKeys;
use app\common\attributes\PublicRoute;
use app\common\attributes\RequiresPermissions;

use support\Redis;

// 代理池控制器（薄壳）：DTO 校验 + 调 Service。对齐 server/src/modules_biz/proxy_pool/proxy_pool.controller.ts
// 鉴权由全局 AuthMiddleware 处理；压测 SSE 流公开（#[PublicRoute] + ticket 校验），其余需 JWT + biz:proxy:* 权限
// biz 模块响应：分页/列表 {rows,total} 装进 Result::data；详情 Result::data；增删改返回 {message}/{id} 装 data（对齐 NestJS 嵌套信封）
class ProxyController
{
    // ========== 初始化 / 调试 ==========

    // GET /proxy/init
    public function init(Request $request): Response
    {
        return Result::data(ProxyPoolService::getInitData());
    }

    // GET /proxy/route-stats
    public function routeStats(Request $request): Response
    {
        return Result::data(ProxyPoolService::getRouteStats());
    }

    // ========== 代理 CRUD ==========

    // GET /proxy/list —— {rows,total}
    public function list(Request $request): Response
    {
        $query = ProxyDto::queryProxy($request->get());
        [$skip, $take] = self::paging($request);
        $result = ProxyPoolService::findAll($query, $skip, $take);
        return Result::data(['rows' => $result['rows'], 'total' => $result['total']]);
    }

    // POST /proxy
    #[RequiresPermissions('biz:proxy:add')]
    public function create(Request $request): Response
    {
        $dto = ProxyDto::createProxy(self::body($request));
        return Result::data(ProxyPoolService::create($dto));
    }

    // POST /proxy/batch
    #[RequiresPermissions('biz:proxy:add')]
    public function createMany(Request $request): Response
    {
        $body = self::body($request);
        $items = is_array($body['items'] ?? null) ? $body['items'] : [];
        $result = ProxyPoolService::createMany($items);
        $msg = $result['failed'] ? "已创建 {$result['created']} 个，失败 {$result['failed']} 个" : "已创建 {$result['created']} 个代理";
        return Result::data(array_merge(['message' => $msg], $result));
    }

    // DELETE /proxy/batch/{ids}
    #[RequiresPermissions('biz:proxy:remove')]
    public function deleteMany(Request $request, string $ids): Response
    {
        $idArr = ProxyDto::parseIntCsv($ids);
        ProxyPoolService::deleteMany($idArr);
        return Result::data(['message' => '已删除 ' . count($idArr) . ' 个代理']);
    }

    // GET /proxy/{id}
    public function getById(Request $request, $id): Response
    {
        return Result::data(ProxyPoolService::findById(ProxyDto::parseInt($id)));
    }

    // PUT /proxy/{id}
    #[RequiresPermissions('biz:proxy:edit')]
    public function update(Request $request, $id): Response
    {
        $dto = ProxyDto::updateProxy(self::body($request));
        return Result::data(ProxyPoolService::update(ProxyDto::parseInt($id), $dto));
    }

    // DELETE /proxy/{id}
    #[RequiresPermissions('biz:proxy:remove')]
    public function delete(Request $request, $id): Response
    {
        return Result::data(ProxyPoolService::delete(ProxyDto::parseInt($id)));
    }

    // GET /proxy/{id}/context-stats
    public function contextStats(Request $request, $id): Response
    {
        return Result::data(ProxyPoolService::getProxyContextStats(ProxyDto::parseInt($id)));
    }

    // ========== 健康检查 ==========

    // POST /proxy/health-check/all
    #[RequiresPermissions('biz:proxy:edit')]
    public function healthCheckAll(Request $request): Response
    {
        $started = ProxyHealthService::tryManualCheckAll();
        return Result::data(['started' => $started, 'message' => $started ? '健康检查完成' : '已有健康检查在进行中，请稍后重试']);
    }

    // POST /proxy/{id}/health-check
    #[RequiresPermissions('biz:proxy:edit')]
    public function healthCheck(Request $request, $id): Response
    {
        return Result::data(ProxyHealthService::checkProxyById(ProxyDto::parseInt($id)));
    }

    // POST /proxy/{id}/quality-check
    #[RequiresPermissions('biz:proxy:edit')]
    public function qualityCheck(Request $request, $id): Response
    {
        return Result::data(ProxyHealthService::checkProxyQuality(ProxyDto::parseInt($id)));
    }

    // GET /proxy/{id}/health-history
    public function healthHistory(Request $request, $id): Response
    {
        return Result::data(ProxyHealthService::getHealthHistory(ProxyDto::parseInt($id)));
    }

    // DELETE /proxy/{id}/health-history
    #[RequiresPermissions('biz:proxy:remove')]
    public function clearHealthHistory(Request $request, $id): Response
    {
        ProxyHealthService::clearHealthHistory(ProxyDto::parseInt($id));
        return Result::data(['message' => '已清除']);
    }

    // POST /proxy/batch-check
    #[RequiresPermissions('biz:proxy:edit')]
    public function batchCheck(Request $request): Response
    {
        $body = self::body($request);
        $urls = is_array($body['urls'] ?? null) ? $body['urls'] : [];
        if (!$urls) {
            return Result::data(['results' => [], 'truncated' => false, 'total' => 0, 'checked' => 0]);
        }
        $truncated = count($urls) > 100;
        $slice = array_slice($urls, 0, 100);
        $results = ProxyHealthService::checkProxyUrls($slice);
        return Result::data(['results' => $results, 'truncated' => $truncated, 'total' => count($urls), 'checked' => count($slice)]);
    }

    // ========== 配置 ==========

    // GET /proxy/config/health-check
    public function getHealthCheckConfig(Request $request): Response
    {
        return Result::data(ProxyHealthService::getConfig());
    }

    // PUT /proxy/config/health-check
    #[RequiresPermissions('biz:proxy:edit')]
    public function updateHealthCheckConfig(Request $request): Response
    {
        $body = self::body($request);
        $partial = [];
        if (array_key_exists('cronEnabled', $body)) {
            $partial['cronEnabled'] = (bool) $body['cronEnabled'];
        }
        return Result::data(ProxyHealthService::updateConfig($partial));
    }

    // GET /proxy/config/transport
    public function getTransportConfig(Request $request): Response
    {
        return Result::data((object) ProxyPoolService::getTransportConfig());
    }

    // PUT /proxy/config/transport
    #[RequiresPermissions('biz:proxy:edit')]
    public function updateTransportConfig(Request $request): Response
    {
        $partial = self::body($request);
        return Result::data((object) ProxyPoolService::updateTransportConfig($partial));
    }

    // ========== 分组 ==========

    // GET /proxy/group/list —— {rows}
    public function listGroups(Request $request): Response
    {
        return Result::data(['rows' => ProxyPoolService::findAllGroups()]);
    }

    // POST /proxy/group
    #[RequiresPermissions('biz:proxy:add')]
    public function createGroup(Request $request): Response
    {
        $dto = ProxyDto::createGroup(self::body($request));
        return Result::data(ProxyPoolService::createGroup($dto));
    }

    // PUT /proxy/group/{id}
    #[RequiresPermissions('biz:proxy:edit')]
    public function updateGroup(Request $request, $id): Response
    {
        $dto = ProxyDto::updateGroup(self::body($request));
        return Result::data(ProxyPoolService::updateGroup(ProxyDto::parseInt($id), $dto));
    }

    // DELETE /proxy/group/{id}
    #[RequiresPermissions('biz:proxy:remove')]
    public function deleteGroup(Request $request, $id): Response
    {
        return Result::data(ProxyPoolService::deleteGroup(ProxyDto::parseInt($id)));
    }

    // POST /proxy/groups/batch —— Record<proxyId, groupId[]>
    public function getProxiesGroups(Request $request): Response
    {
        $body = self::body($request);
        $proxyIds = ProxyDto::parseIntArray($body['proxyIds'] ?? []);
        return Result::data((object) ProxyPoolService::getProxiesGroupIds($proxyIds));
    }

    // GET /proxy/{id}/groups —— {groupIds}
    public function getProxyGroups(Request $request, $id): Response
    {
        return Result::data(['groupIds' => ProxyPoolService::getProxyGroupIds(ProxyDto::parseInt($id))]);
    }

    // PUT /proxy/{id}/groups
    #[RequiresPermissions('biz:proxy:edit')]
    public function setProxyGroups(Request $request, $id): Response
    {
        $body = self::body($request);
        $groupIds = ProxyDto::parseIntArray($body['groupIds'] ?? []);
        return Result::data(ProxyPoolService::setProxyGroups(ProxyDto::parseInt($id), $groupIds));
    }

    // ========== TLS 指纹 ==========

    // GET /proxy/tls-profiles/list —— {rows}
    public function listTlsProfiles(Request $request): Response
    {
        return Result::data(['rows' => TlsFingerprintService::findAll()]);
    }

    // GET /proxy/tls-profiles/{id}
    public function getTlsProfile(Request $request, $id): Response
    {
        return Result::data(TlsFingerprintService::findById(ProxyDto::parseInt($id)));
    }

    // POST /proxy/tls-profiles
    #[RequiresPermissions('biz:proxy:add')]
    public function createTlsProfile(Request $request): Response
    {
        $dto = ProxyDto::createTlsProfile(self::body($request));
        return Result::data(TlsFingerprintService::create($dto));
    }

    // PUT /proxy/tls-profiles/{id}
    #[RequiresPermissions('biz:proxy:edit')]
    public function updateTlsProfile(Request $request, $id): Response
    {
        $dto = ProxyDto::updateTlsProfile(self::body($request));
        return Result::data(TlsFingerprintService::update(ProxyDto::parseInt($id), $dto));
    }

    // DELETE /proxy/tls-profiles/{id}
    #[RequiresPermissions('biz:proxy:remove')]
    public function deleteTlsProfile(Request $request, $id): Response
    {
        return Result::data(TlsFingerprintService::remove(ProxyDto::parseInt($id)));
    }

    // POST /proxy/tls-profiles/test
    #[RequiresPermissions('biz:proxy:edit')]
    public function testTlsProfile(Request $request): Response
    {
        $dto = ProxyDto::testTlsProfile(self::body($request));
        return Result::data(TlsFingerprintService::testProfile($dto['host'], $dto['port'] ?? 443, $dto['profileId'] ?? null));
    }

    // ========== ClickHouse 统计（PHP 端降级，connected:false）==========

    // GET /proxy/stats/dashboard
    public function getDashboard(Request $request): Response
    {
        return Result::data(ProxyStatsChService::queryDashboard((string) ($request->get('timeRange') ?: '1h')));
    }

    // GET /proxy/stats/switch-logs
    public function getSwitchLogs(Request $request): Response
    {
        $pageSize = (int) ($request->get('pageSize') ?: 50);
        $pageNum = (int) ($request->get('pageNum') ?: 1);
        return Result::data(ProxyStatsChService::querySwitchLogs([
            'proxyId' => $request->get('proxyId') ? (int) $request->get('proxyId') : null,
            'switchSource' => $request->get('switchSource'),
            'contextKey' => $request->get('contextKey'),
            'limit' => $pageSize,
            'offset' => ($pageNum - 1) * $pageSize,
        ]));
    }

    // GET /proxy/{id}/latency-trend
    public function getLatencyTrend(Request $request, $id): Response
    {
        return Result::data(ProxyStatsChService::queryLatencyTrend(ProxyDto::parseInt($id), (string) ($request->get('timeRange') ?: '1h'), $request->get('contextKey')));
    }

    // GET /proxy/{id}/context-history
    public function getContextHistory(Request $request, $id): Response
    {
        return Result::data(ProxyStatsChService::queryContextHistory(ProxyDto::parseInt($id), (string) ($request->get('timeRange') ?: '1h')));
    }

    // ========== 压测 ==========

    // POST /proxy/stress-test
    #[RequiresPermissions('biz:proxy:edit')]
    public function stressTestStart(Request $request): Response
    {
        $body = self::body($request);
        if (!isset($body['proxyId']) || (int) $body['proxyId'] <= 0) {
            throw new ApiException('proxyId 必填', 400);
        }
        return Result::data(ProxyStressService::startTask($body));
    }

    // POST /proxy/stress-test/stop/{taskId}
    #[RequiresPermissions('biz:proxy:edit')]
    public function stressTestStop(Request $request, string $taskId): Response
    {
        $err = ProxyStressService::stopTask($taskId);
        if ($err) {
            throw new ApiException($err, 400);
        }
        return Result::data(['message' => '已停止']);
    }

    // GET /proxy/stress-test/tasks
    public function stressTestTasks(Request $request): Response
    {
        return Result::data(ProxyStressService::listTasks());
    }

    // GET /proxy/stress-test/targets
    public function stressTestTargets(Request $request): Response
    {
        return Result::data(ProxyStressService::getPresetTargets());
    }

    // GET /proxy/stress-test/stream/{taskId}?ticket= —— 公开，ticket 认证；SSE 流式进度
    //
    // Webman/Workerman SSE：返回 Transfer-Encoding: chunked 的空 body 响应（框架发头并保持连接开放），
    // 随后用 Workerman\Timer 周期轮询 Redis 进度 List，把新条目按 SSE 帧 chunk 编码后 raw 写入连接，
    // 收到终态(done/error/stopped)或客户端断开则发结束 chunk 并关闭。前端用 EventSource 消费（见 stress_test_dialog.vue）
    #[PublicRoute]
    public function stressTestStream(Request $request, string $taskId): Response
    {
        $ticket = (string) ($request->get('ticket') ?? '');
        $meta = ProxyStressService::getTaskMeta($taskId);
        if (empty($meta['status'])) {
            return new Response(404, ['Content-Type' => 'application/json; charset=utf-8'], json_encode(['error' => '任务不存在']));
        }
        if ($ticket === '' || $ticket !== ($meta['ticket'] ?? '')) {
            return new Response(403, ['Content-Type' => 'application/json; charset=utf-8'], json_encode(['error' => 'ticket 无效']));
        }

        $connection = $request->connection;
        $progressKey = RedisKeys::proxyStressProgress($taskId);
        $terminal = ['done', 'error', 'stopped'];

        // chunk 编码并 raw 发送一帧（HTTP/1.1 chunked：长度(hex)\r\n + 数据 \r\n）
        $sendFrame = function (array $snap) use ($connection) {
            $payload = 'data: ' . json_encode($snap, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) . "\n\n";
            $chunk = dechex(strlen($payload)) . "\r\n" . $payload . "\r\n";
            $connection->send($chunk, true);
        };

        // 先发 connected 帧
        $sendFrame(['type' => 'connected', 'data' => ['taskId' => $taskId, 'status' => $meta['status']]]);

        $cursor = 0; // 已读 List 索引
        $closed = false;
        $timerId = null;

        $finish = function () use ($connection, &$closed, &$timerId) {
            if ($closed) {
                return;
            }
            $closed = true;
            if ($timerId !== null) {
                Timer::del($timerId);
            }
            // 结束 chunk
            $connection->send("0\r\n\r\n", true);
            $connection->close();
        };

        // 初次若已是终态，补发 result/error 后结束
        if (in_array($meta['status'], $terminal, true)) {
            // 把 List 里已有的进度（含终态）全部补发
            $items = Redis::lRange($progressKey, 0, -1);
            foreach ($items as $item) {
                $snap = json_decode($item, true);
                if (is_array($snap)) {
                    $sendFrame($snap);
                }
            }
            $finish();
            return new Response(200, self::sseHeaders(), '');
        }

        // 轮询：每 500ms 读 List 新增条目，遇终态结束
        $timerId = Timer::add(0.5, function () use ($progressKey, &$cursor, $sendFrame, $finish, $terminal, &$closed) {
            if ($closed) {
                return;
            }
            $len = (int) Redis::lLen($progressKey);
            if ($len > $cursor) {
                $items = Redis::lRange($progressKey, $cursor, $len - 1);
                $cursor = $len;
                foreach ($items as $item) {
                    $snap = json_decode($item, true);
                    if (!is_array($snap)) {
                        continue;
                    }
                    $sendFrame($snap);
                    if (in_array($snap['type'] ?? '', $terminal, true)) {
                        $finish();
                        return;
                    }
                }
            }
        });

        // 客户端断开时清理 Timer
        $connection->onClose = function () use (&$closed, &$timerId) {
            $closed = true;
            if ($timerId !== null) {
                Timer::del($timerId);
                $timerId = null;
            }
        };

        // 返回 chunked 头响应，空 body：框架发头并保持连接开放，后续由 Timer raw 推送 chunk 帧
        return new Response(200, self::sseHeaders(), '');
    }

    // ========== 工具 ==========

    private static function sseHeaders(): array
    {
        return [
            'Content-Type' => 'text/event-stream; charset=utf-8',
            'Cache-Control' => 'no-cache',
            'Connection' => 'keep-alive',
            'X-Accel-Buffering' => 'no',
            'Transfer-Encoding' => 'chunked',
        ];
    }

    // PaginationPipe：take = pageSize ?? 0；skip = pageNum ? (pageNum-1)*pageSize : 0
    private static function paging(Request $request): array
    {
        $pageNum = $request->get('pageNum');
        $pageSize = $request->get('pageSize');
        $take = is_numeric($pageSize) ? (int) $pageSize : 0;
        $skip = is_numeric($pageNum) ? ((int) $pageNum - 1) * $take : 0;
        return [$skip, $take];
    }

    // @Body JSON 体（对象）
    private static function body(Request $request): array
    {
        $body = json_decode($request->rawBody(), true);
        return is_array($body) ? $body : [];
    }
}
