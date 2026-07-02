<?php

namespace app\modules\monitor\log;

use support\Db;
use support\Redis;
use app\common\Env;
use app\common\RedisKeys;
use app\common\LogScrub;

// 日志服务：操作日志落库（对齐 NestJS LogService.addOperLog）。登录日志由 login 模块写
class LogService
{
    public static function addOperLog($request, $attr, array $body): void
    {
        $userId = $request->userId;
        $operName = Redis::get(RedisKeys::adminName($userId)) ?? '未知';
        $deptName = Redis::get(RedisKeys::adminDeptName($userId)) ?? '';
        $code = $body['code'] ?? 200;
        $status = $code === 200 ? 0 : 1;

        // 写库前按字段名 denylist 脱敏（防密码/第三方密钥落 oper_param，对齐 NestJS scrubSensitiveData）
        $param = $attr->saveRequest
            ? json_encode(LogScrub::scrub([
                'params' => $request->route?->param() ?? [],
                'query' => $request->get(),
                'body' => $request->post(),
            ]), JSON_UNESCAPED_UNICODE)
            : '';
        $json = $attr->saveResponse ? json_encode($body, JSON_UNESCAPED_UNICODE) : '';

        Db::table('mon_oper_log')->insert([
            'title' => $attr->title,
            'business_type' => $attr->businessType,
            'method' => $request->controller . '.' . $request->action . '()',
            'request_method' => $request->method(),
            'operator_type' => 1,
            'oper_name' => $operName,
            'dept_name' => $deptName,
            'oper_url' => $request->path(),
            'oper_ip' => $request->getRealIp(),
            'oper_location' => '',
            'oper_param' => $param,
            'json_result' => $json,
            'status' => $status,
            'errorMsg' => $status === 1 ? ($body['msg'] ?? '') : '',
            'oper_time' => gmdate('Y-m-d\TH:i:s'),
        ]);
    }

    // ========== 操作日志查询/删除 ==========

    // oper_log 可排序列白名单：属性名/物理列均接受 -> 物理列（防注入，对齐 Go whitelist）
    private const OPER_SORT = [
        'operId' => 'oper_id', 'oper_id' => 'oper_id',
        'title' => 'title',
        'businessType' => 'business_type', 'business_type' => 'business_type',
        'operName' => 'oper_name', 'oper_name' => 'oper_name',
        'operTime' => 'oper_time', 'oper_time' => 'oper_time',
        'status' => 'status',
    ];

    // 操作日志列名映射：物理列 -> camelCase JSON 键
    private const OPER_COLS = 'oper_id AS operId, title, business_type AS businessType, method, '
        . 'request_method AS requestMethod, operator_type AS operatorType, oper_name AS operName, '
        . 'dept_name AS deptName, oper_url AS operUrl, oper_ip AS operIp, oper_location AS operLocation, '
        . 'oper_param AS operParam, json_result AS jsonResult, status, `errorMsg`, oper_time AS operTime';

    // 分页查询：title/operName 模糊、businessType 精确、status 精确（0/空跳过）、params 时间范围
    // 主排序白名单列（可空），始终追加 oper_time DESC 二级排序（对齐 NestJS addOrderBy）
    public static function operLogList(array $dto, array $page): array
    {
        $q = Db::table('mon_oper_log');
        if (!empty($dto['title'])) {
            $q->where('title', 'like', '%' . $dto['title'] . '%');
        }
        if (!empty($dto['operName'])) {
            $q->where('oper_name', 'like', '%' . $dto['operName'] . '%');
        }
        if (!empty($dto['businessType'])) {
            $q->where('business_type', $dto['businessType']);
        }
        if (!empty($dto['status'])) {
            $q->where('status', $dto['status']);
        }
        self::applyDateRange($q, 'oper_time', $dto['params'] ?? null);
        $total = (clone $q)->count();
        self::applyOrder($q, self::OPER_SORT, $page['orderByColumn'], $page['isAsc']);
        $q->orderBy('oper_time', 'desc');
        $rows = self::fetch($q, self::OPER_COLS, $page['offset'], $page['limit']);
        return ['rows' => array_map([self::class, 'operRow'], $rows), 'total' => $total];
    }

    // DELETE WHERE oper_id IN (...)，删不存在的为无操作
    public static function deleteOperLog(array $ids): void
    {
        $ids = array_map('intval', $ids);
        if ($ids) {
            Db::table('mon_oper_log')->whereIn('oper_id', $ids)->delete();
        }
    }

    // 清空操作日志：DELETE FROM mon_oper_log
    public static function cleanOperLog(): void
    {
        Db::table('mon_oper_log')->delete();
    }

    // ========== 登录日志查询/删除 ==========

    // logininfor 可排序列白名单（无 risk_score，对齐共享 schema）
    private const LOGININFOR_SORT = [
        'infoId' => 'info_id', 'info_id' => 'info_id',
        'userName' => 'user_name', 'user_name' => 'user_name',
        'ipaddr' => 'ipaddr',
        'loginTime' => 'login_time', 'login_time' => 'login_time',
        'status' => 'status',
    ];

    private const LOGININFOR_COLS = 'info_id AS infoId, user_name AS userName, ipaddr, '
        . 'login_location AS loginLocation, browser, os, status, msg, login_time AS loginTime';

    // 分页查询：ipaddr/userName 模糊、status 精确、params 时间范围
    // 无默认二级排序（对齐 NestJS：仅 orderByColumn 存在时排序，否则 DB 自然序）
    public static function logininforList(array $dto, array $page): array
    {
        $q = Db::table('mon_logininfor');
        if (!empty($dto['ipaddr'])) {
            $q->where('ipaddr', 'like', '%' . $dto['ipaddr'] . '%');
        }
        if (!empty($dto['userName'])) {
            $q->where('user_name', 'like', '%' . $dto['userName'] . '%');
        }
        // status 为字符串：JS 真值判断下 '0' 也过滤（区别于 oper_log 的 number 0 跳过），仅 null/'' 不过滤
        if ($dto['status'] !== null && $dto['status'] !== '') {
            $q->where('status', $dto['status']);
        }
        self::applyDateRange($q, 'login_time', $dto['params'] ?? null);
        $total = (clone $q)->count();
        self::applyOrder($q, self::LOGININFOR_SORT, $page['orderByColumn'], $page['isAsc']);
        $rows = self::fetch($q, self::LOGININFOR_COLS, $page['offset'], $page['limit']);
        return ['rows' => array_map([self::class, 'logininforRow'], $rows), 'total' => $total];
    }

    // DELETE WHERE info_id IN (...)
    public static function deleteLogininfor(array $ids): void
    {
        $ids = array_map('intval', $ids);
        if ($ids) {
            Db::table('mon_logininfor')->whereIn('info_id', $ids)->delete();
        }
    }

    // 清空登录日志：DELETE FROM mon_logininfor
    public static function cleanLogininfor(): void
    {
        Db::table('mon_logininfor')->delete();
    }

    // ========== 私有工具 ==========

    // params 时间范围：按业务时区日界转 UTC（Env::bizDateRange），begin/end 各自可选、右闭
    private static function applyDateRange($q, string $col, $params): void
    {
        if (!is_array($params)) {
            return;
        }
        [$lo, $hi] = Env::bizDateRange($params['beginTime'] ?? null, $params['endTime'] ?? null);
        if ($lo) {
            $q->where($col, '>=', $lo);
        }
        if ($hi) {
            $q->where($col, '<=', $hi);
        }
    }

    // 主排序：列名走白名单（未命中直接忽略，对齐 Go），isAsc='descending' 为 DESC 否则 ASC
    private static function applyOrder($q, array $whitelist, ?string $orderByColumn, ?string $isAsc): void
    {
        if (!$orderByColumn || !isset($whitelist[$orderByColumn])) {
            return;
        }
        $dir = $isAsc === 'descending' ? 'desc' : 'asc';
        $q->orderBy($whitelist[$orderByColumn], $dir);
    }

    // 取数：limit=0（前端未传 pageSize）时不加 limit/offset，返回全部（对齐 TypeORM take(0)）
    private static function fetch($q, string $cols, int $offset, int $limit): array
    {
        if ($limit > 0) {
            $q->offset($offset)->limit($limit);
        }
        return $q->selectRaw($cols)->get()->all();
    }

    // oper_log 行 -> JSON：整型字段转 int，oper_time 转 ISO-8601 UTC
    private static function operRow(object $row): array
    {
        $a = (array) $row;
        $a['operId'] = (int) $a['operId'];
        $a['status'] = (int) $a['status'];
        $a['operTime'] = self::toIso($a['operTime']);
        return $a;
    }

    // logininfor 行 -> JSON：infoId 转 int，status 保持字符串，login_time 转 ISO-8601 UTC
    private static function logininforRow(object $row): array
    {
        $a = (array) $row;
        $a['infoId'] = (int) $a['infoId'];
        $a['loginTime'] = self::toIso($a['loginTime']);
        return $a;
    }

    // MySQL datetime（UTC）-> ISO-8601 UTC：2024-11-25T23:36:23.000Z（对齐 Express res.json 序列化 Date）
    private static function toIso(?string $dt): ?string
    {
        return $dt ? gmdate('Y-m-d\TH:i:s', strtotime($dt . ' UTC')) . '.000Z' : null;
    }
}
