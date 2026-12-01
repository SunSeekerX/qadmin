<?php

namespace app\modules\monitor\worker;

use app\common\ApiException;
use app\common\Jwt;
use app\common\Logger;
use app\common\RedisKeys;
use app\common\Request;
use app\modules\login\AuthService;
use app\modules\system\tenant\TenantContext;
use app\modules\system\tenant\TenantService;
use support\Redis;
use support\Response;
use Workerman\Timer;

final class WorkerStream
{
    private static array $subscribers = [];
    private static ?int $timer = null;
    private static ?string $latest = null;

    public static function authorize(string $token): void
    {
        try {
            $claims = Jwt::parse($token);
        } catch (\Throwable) {
            throw new ApiException('登录状态已过期', 401);
        }
        $tenantId = AuthService::validateToken((int) $claims['userId'], (int) $claims['pv'], $token, (int) ($claims['tenantId'] ?? 0));
        if (TenantContext::isEnabled()) {
            TenantContext::runWithTenant($tenantId, static fn () => TenantService::validTenant($tenantId));
        }
        $raw = Redis::get(RedisKeys::adminPermissions((int) $claims['userId']));
        $permissions = $raw === null ? null : json_decode($raw, true);
        if (!is_array($permissions)) {
            throw new ApiException('登录状态已过期', 401);
        }
        if (!in_array('*:*:*', $permissions, true) && !in_array('monitor:resource:list', $permissions, true)) {
            throw new ApiException('暂无权限访问，请联系管理员', 403);
        }
    }

    public static function response(Request $request): Response
    {
        $header = (string) $request->header('authorization');
        if (!str_starts_with($header, 'Bearer ')) {
            throw new ApiException('登录状态已过期', 401);
        }
        $token = substr($header, 7);
        self::authorize($token);
        $connection = $request->connection;
        $id = spl_object_id($connection);
        self::$subscribers[$id] = ['connection' => $connection, 'token' => $token, 'previous' => null, 'sentAt' => microtime(true)];
        $previousClose = $connection->onClose;
        $connection->onClose = static function ($connection) use ($id, $previousClose): void {
            self::unsubscribe($id);
            if ($previousClose) {
                $previousClose($connection);
            }
        };
        $connection->onBufferFull = static function () use ($id): void {
            self::finish($id, true);
        };
        if (self::$timer === null) {
            self::$timer = Timer::add(5, static fn () => self::tick());
        }
        // 下一次事件循环再发正文，保证框架先写出 HTTP 响应头。
        Timer::add(0.001, static function () use ($id): void {
            if (!isset(self::$subscribers[$id])) {
                return;
            }
            if (self::$latest === null) {
                self::tick();
            } else {
                self::deliver($id);
            }
        }, [], false);
        return new Response(200, [
            'Content-Type' => 'text/event-stream; charset=utf-8',
            'Cache-Control' => 'no-cache, no-transform',
            'X-Accel-Buffering' => 'no',
            'Transfer-Encoding' => 'chunked',
            'Connection' => 'keep-alive',
        ], '');
    }

    private static function tick(): void
    {
        if (!self::$subscribers) {
            return;
        }
        try {
            $cluster = WorkerService::metrics();
            $cluster['metrics'] = (object) $cluster['metrics'];
            $cluster['slots'] = (object) $cluster['slots'];
            self::$latest = json_encode(['cluster' => $cluster], JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
        } catch (\Throwable $error) {
            Logger::error('WorkerStream', $error->__toString());
            foreach (array_keys(self::$subscribers) as $id) {
                self::finish($id);
            }
            return;
        }
        foreach (array_keys(self::$subscribers) as $id) {
            self::deliver($id);
        }
    }

    private static function deliver(int $id): void
    {
        if (!isset(self::$subscribers[$id])) {
            return;
        }
        $subscriber = self::$subscribers[$id];
        try {
            self::authorize($subscriber['token']);
        } catch (\Throwable) {
            self::finish($id);
            return;
        }
        if ($subscriber['previous'] !== self::$latest) {
            $event = $subscriber['previous'] === null ? 'snapshot' : 'patch';
            $body = "event: $event\ndata: " . self::$latest . "\n\n";
        } elseif (microtime(true) - $subscriber['sentAt'] >= 15) {
            $body = ": heartbeat\n\n";
        } else {
            return;
        }
        $sent = $subscriber['connection']->send(dechex(strlen($body)) . "\r\n" . $body . "\r\n", true);
        if ($sent === false) {
            self::finish($id, true);
        } elseif (isset(self::$subscribers[$id])) {
            self::$subscribers[$id]['previous'] = self::$latest;
            self::$subscribers[$id]['sentAt'] = microtime(true);
        }
    }

    private static function finish(int $id, bool $discard = false): void
    {
        if (!isset(self::$subscribers[$id])) {
            return;
        }
        $connection = self::$subscribers[$id]['connection'];
        self::unsubscribe($id);
        if ($discard) {
            $connection->destroy();
        } else {
            $connection->close("0\r\n\r\n", true);
        }
    }

    private static function unsubscribe(int $id): void
    {
        unset(self::$subscribers[$id]);
        if (!self::$subscribers && self::$timer !== null) {
            Timer::del(self::$timer);
            self::$timer = null;
            self::$latest = null;
        }
    }
}
