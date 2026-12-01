<?php

namespace Workerman {
    final class Timer {
        public static array $timers = [];
        private static int $next = 0;
        public static function add($seconds, $callback, $args = [], $persistent = true): int { $id = ++self::$next; self::$timers[$id] = [$seconds, $callback, $persistent]; return $id; }
        public static function del($id): void { unset(self::$timers[$id]); }
        public static function initial(): void { foreach (self::$timers as $id => [$seconds, $callback, $persistent]) { if (!$persistent) { unset(self::$timers[$id]); $callback(); } } }
        public static function tick(): void { foreach (self::$timers as [$seconds, $callback, $persistent]) { if ($persistent) $callback(); } }
    }
}
namespace support {
    final class Db {
        public static array $tenants = [];
        public static array $contexts = [];
        private array $conditions = [];
        public static function table($table): self { if ($table !== 'sys_tenant') throw new \RuntimeException('Unexpected database access'); return new self(); }
        public function where($key, $value): self { $this->conditions[$key] = $value; return $this; }
        public function first() {
            $tenantId = $this->conditions['tenant_id'];
            self::$contexts[] = \app\modules\system\tenant\TenantContext::getTenantId();
            $row = self::$tenants[$tenantId] ?? null;
            return $row && $row->del_flag === '0' ? $row : null;
        }
    }
    final class Redis {
        public static string $permissions = '["monitor:resource:list"]';
        public static function get($key) { return self::$permissions; }
    }
    final class Response {
        public function __construct(public $status, public $headers, public $body) {}
    }
}
namespace app\common {
    final class Env { public static bool $tenantEnabled = true; public static function tenantEnable(): bool { return self::$tenantEnabled; } }
    final class Jwt {
        public static bool $expired = false;
        public static function parse($token): array { if (self::$expired) throw new \RuntimeException('expired'); return ['userId' => 7, 'pv' => 1]; }
    }
    final class RedisKeys { public static function adminPermissions($userId): string { return 'permission:' . $userId; } }
    final class Logger { public static function error($context, $message): void {} }
    final class ApiException extends \RuntimeException {}
    final class Request {
        public function __construct(public $connection, private string $authorization = 'Bearer fixture') {}
        public function header($name) { return $this->authorization; }
    }
}
namespace app\modules\login {
    final class AuthService {
        public static bool $active = true;
        public static array $tenantIds = [];
        public static function validateToken($userId, $pv, $token, $tenant): int { if (!self::$active) throw new \RuntimeException('logged out'); return self::$tenantIds[$token] ?? 0; }
    }
}
namespace app\modules\system\i18n {
    final class BizErrors { public static function bizError($code, $args = null): \app\common\ApiException { return new \app\common\ApiException($code, 403); } }
}
namespace app\modules\monitor\worker {
    final class WorkerService {
        public static int $reads = 0;
        public static array $current = ['workers' => [], 'metrics' => [], 'slots' => []];
        public static function metrics(): array { self::$reads++; return self::$current; }
    }
}
namespace {
    require dirname(__DIR__) . '/app/modules/system/tenant/TenantContext.php';
    require dirname(__DIR__) . '/app/modules/system/tenant/TenantService.php';
    require dirname(__DIR__) . '/app/modules/monitor/worker/WorkerStream.php';
    use app\common\Request;
    use app\modules\monitor\worker\WorkerService;
    use app\modules\monitor\worker\WorkerStream;
    use Workerman\Timer;

    final class Connection {
        public $onClose = null;
        public $onBufferFull = null;
        public array $frames = [];
        public bool $closed = false;
        public function send($value, $raw = false) { $this->frames[] = $value; return true; }
        public function close($value = null, $raw = false): void { if ($value !== null) $this->frames[] = $value; $this->closed = true; if ($this->onClose) ($this->onClose)($this); }
        public function destroy(): void { $this->close(); }
    }
    function check($condition, $message): void { if (!$condition) throw new \RuntimeException($message); }
    $first = new Connection(); $second = new Connection();
    $response = WorkerStream::response(new Request($first));
    WorkerStream::response(new Request($second));
    check($response->headers['Content-Type'] === 'text/event-stream; charset=utf-8', 'SSE response');
    check($first->frames === [], 'Headers precede data');
    Timer::initial();
    check(WorkerService::$reads === 1, 'Connections share one snapshot read');
    check(str_contains($first->frames[0], 'event: snapshot') && str_contains($second->frames[0], 'event: snapshot'), 'Each subscriber receives a snapshot');
    preg_match('/data: (.+)\n/', $first->frames[0], $matches);
    $body = json_decode($matches[1]);
    check(array_keys((array) $body) === ['cluster'] && is_object($body->cluster->metrics) && is_object($body->cluster->slots), 'Only cluster and map-shaped empty metrics');
    Timer::tick();
    check(count($first->frames) === 1 && WorkerService::$reads === 2, 'Unchanged sample not sent');
    WorkerService::$current['workers'] = [['id' => 'new']];
    Timer::tick();
    check(str_contains($first->frames[1], 'event: patch'), 'Changed cluster patch');
    $late = new Connection(); WorkerStream::response(new Request($late)); Timer::initial();
    check(WorkerService::$reads === 3 && str_contains($late->frames[0], 'event: snapshot'), 'Reconnect uses current full snapshot');
    $subscribers = new \ReflectionProperty(WorkerStream::class, 'subscribers');
    $entries = $subscribers->getValue();
    foreach ($entries as &$entry) $entry['sentAt'] = microtime(true) - 16;
    unset($entry); $subscribers->setValue(null, $entries); Timer::tick();
    check(str_contains($first->frames[2], ': heartbeat'), 'Idle heartbeat');
    $first->close(); $second->close(); $late->close();
    check(Timer::$timers === [], 'Last disconnect stops shared timer');
    foreach (['permission', 'logout', 'expiry', 'buffer'] as $case) {
        \support\Redis::$permissions = '["monitor:resource:list"]';
        \app\modules\login\AuthService::$active = true; \app\common\Jwt::$expired = false;
        $connection = new Connection(); WorkerStream::response(new Request($connection)); Timer::initial();
        if ($case === 'permission') \support\Redis::$permissions = '[]';
        if ($case === 'logout') \app\modules\login\AuthService::$active = false;
        if ($case === 'expiry') \app\common\Jwt::$expired = true;
        if ($case === 'buffer') ($connection->onBufferFull)(); else Timer::tick();
        check($connection->closed && Timer::$timers === [], 'Revocation/slow subscriber cleanup: ' . $case);
    }
    \app\common\Jwt::$expired = false; \app\modules\login\AuthService::$active = true; \support\Redis::$permissions = '[]';
    try { WorkerStream::response(new Request(new Connection())); throw new \RuntimeException('permission accepted'); } catch (\app\common\ApiException $error) { check($error->getCode() === 403, 'Permission rejected before headers'); }
    \support\Redis::$permissions = '["monitor:resource:list"]';
    \app\modules\login\AuthService::$tenantIds = ['tenant_one' => 7, 'tenant_two' => 9];
    foreach (['expired', 'disabled', 'deleted'] as $case) {
        foreach ([7, 9] as $tenantId) \support\Db::$tenants[$tenantId] = (object) ['name' => 'Tenant ' . $tenantId, 'status' => '0', 'del_flag' => '0', 'expire_time' => gmdate('Y-m-d H:i:s', time() + 3600)];
        \app\modules\system\tenant\TenantContext::setStore(999);
        \app\modules\system\tenant\TenantContext::setIgnore(true);
        $restricted = new Connection(); $unaffected = new Connection();
        WorkerStream::response(new Request($restricted, 'Bearer tenant_one'));
        WorkerStream::response(new Request($unaffected, 'Bearer tenant_two'));
        Timer::initial();
        if ($case === 'expired') \support\Db::$tenants[7]->expire_time = gmdate('Y-m-d H:i:s', time() - 60);
        if ($case === 'disabled') \support\Db::$tenants[7]->status = '1';
        if ($case === 'deleted') \support\Db::$tenants[7]->del_flag = '2';
        Timer::tick();
        check($restricted->closed && !$unaffected->closed, 'Only the invalid tenant stream closes: ' . $case);
        check(count($restricted->frames) === 2 && $restricted->frames[1] === "0\r\n\r\n", 'No new metrics/heartbeat after tenant invalidation');
        check(\app\modules\system\tenant\TenantContext::getTenantId() === 999 && \app\modules\system\tenant\TenantContext::isIgnore(), 'Tenant context restored after success and failure');
        check(count($subscribers->getValue()) === 1, 'Invalid tenant unsubscribed');
        $unaffected->close();
        check(Timer::$timers === [], 'Tenant expiry cleanup stops final shared timer');
    }
    $before = count(\support\Db::$contexts);
    WorkerStream::authorize('fixture');
    check(count(\support\Db::$contexts) === $before, 'Platform tenant zero stays valid without tenant lookup');
    \app\common\Env::$tenantEnabled = false;
    WorkerStream::authorize('tenant_one');
    check(count(\support\Db::$contexts) === $before, 'Single-tenant mode skips tenant validity lookup');
    \app\common\Env::$tenantEnabled = true;
    \app\modules\system\tenant\TenantContext::clear();
    try { WorkerStream::authorize('tenant_one'); } catch (\app\common\ApiException) {}
    check(!\app\modules\system\tenant\TenantContext::hasStore(), 'Timer callback does not leave a tenant context');
    check(array_diff(\support\Db::$contexts, [7, 9]) === [], 'Tenant check always sees its own verified tenant');
    echo "PHP worker stream shared sampling, snapshot/patch/heartbeat, reconnect, permission/logout/expiry, tenant validity/context and backpressure passed\n";
}
