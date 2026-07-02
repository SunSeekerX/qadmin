<?php

namespace app\modules\infra\api_log;

use support\Db;
use app\common\Env;
use app\common\ApiException;

// API 日志服务：静态方法 + query builder，逐行对齐 NestJS ApiLogService
// 日志表（api_access_log / api_error_log）按约定无 BaseEntity、无 tenant_id、无 update_time、无软删
class ApiLogService
{
    // 写访问日志（热路径，调用方 fire-and-forget）。create_time 由调用方传入 UTC 字符串
    public static function addAccessLog(array $row): void
    {
        Db::table('api_access_log')->insert($row);
    }

    // 写错误日志（热路径，调用方 fire-and-forget）
    public static function addErrorLog(array $row): void
    {
        Db::table('api_error_log')->insert($row);
    }

    // 分页查询访问日志：requestUrl LIKE，userId 等值（仅 truthy 时过滤），params 时间范围 BETWEEN
    public static function accessList(array $dto, int $skip, int $take): array
    {
        $build = function () use ($dto) {
            $q = Db::table('api_access_log');
            if (!empty($dto['requestUrl'])) {
                $q->where('request_url', 'like', '%' . $dto['requestUrl'] . '%');
            }
            // userId 仅在 truthy 时过滤（复刻 NestJS falsy 守卫：userId=0 不过滤）
            if (!empty($dto['userId'])) {
                $q->where('user_id', (int) $dto['userId']);
            }
            if (!empty($dto['params']) && is_array($dto['params'])) {
                // 业务时区日界转 UTC（Env::bizDateRange），begin/end 各自可选、右闭
                [$lo, $hi] = Env::bizDateRange($dto['params']['beginTime'] ?? null, $dto['params']['endTime'] ?? null);
                if ($lo) {
                    $q->where('create_time', '>=', $lo);
                }
                if ($hi) {
                    $q->where('create_time', '<=', $hi);
                }
            }
            return $q;
        };

        $total = (int) $build()->count();
        // take=0（前端未传 pageSize）复刻 TypeORM LIMIT 0：返回空 rows，total 真实
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('id', 'desc')->offset($skip)->limit($take)->get()->all();
        return ['rows' => array_map([self::class, 'mapAccessRow'], $rows), 'total' => $total];
    }

    // 分页查询错误日志：requestUrl LIKE，processStatus 等值（精确匹配，无 LIKE）
    public static function errorList(array $dto, int $skip, int $take): array
    {
        $build = function () use ($dto) {
            $q = Db::table('api_error_log');
            if (!empty($dto['requestUrl'])) {
                $q->where('request_url', 'like', '%' . $dto['requestUrl'] . '%');
            }
            // processStatus 精确匹配；'0' 是合法值不可当空跳过，仅 null/'' 不过滤
            if (isset($dto['processStatus']) && $dto['processStatus'] !== '') {
                $q->where('process_status', $dto['processStatus']);
            }
            return $q;
        };

        $total = (int) $build()->count();
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('id', 'desc')->offset($skip)->limit($take)->get()->all();
        return ['rows' => array_map([self::class, 'mapErrorRow'], $rows), 'total' => $total];
    }

    // 更新错误日志处理状态：先查存在性，不存在抛错；仅更新 process_status（日志表无 update_time）
    public static function updateErrorProcess(int $id, string $processStatus): void
    {
        $exist = Db::table('api_error_log')->where('id', $id)->first();
        if (!$exist) {
            throw new ApiException('错误日志不存在');
        }
        Db::table('api_error_log')->where('id', $id)->update(['process_status' => $processStatus]);
    }

    // 清空访问日志：无条件 DELETE（对齐 NestJS createQueryBuilder().delete()，非 TRUNCATE，自增不重置）
    public static function cleanAccess(): void
    {
        Db::table('api_access_log')->delete();
    }

    // 删除某时间点之前的访问日志，分批 LIMIT 1000，返回删除条数
    public static function cleanAccessBefore(string $cutoff): int
    {
        return self::deleteBefore('api_access_log', $cutoff);
    }

    // 删除某时间点之前的错误日志，分批 LIMIT 1000，返回删除条数
    public static function cleanErrorBefore(string $cutoff): int
    {
        return self::deleteBefore('api_error_log', $cutoff);
    }

    // 分批删除过期日志：单批 1000 条循环到无更多。table 为内部常量表名（非用户输入），cutoff 绑定
    private static function deleteBefore(string $table, string $cutoff): int
    {
        $total = 0;
        for (;;) {
            $affected = Db::affectingStatement(
                "DELETE FROM `$table` WHERE create_time < ? LIMIT 1000",
                [$cutoff],
            );
            $total += $affected;
            if ($affected < 1000) {
                break;
            }
        }
        return $total;
    }

    // 访问日志行：snake_case -> camelCase；create_time 转 ISO-8601 UTC（与各模块 toIso 一致）
    private static function mapAccessRow(object $row): array
    {
        return [
            'id' => $row->id,
            'userId' => $row->user_id,
            'requestMethod' => $row->request_method,
            'requestUrl' => $row->request_url,
            'requestParams' => $row->request_params,
            'userIp' => $row->user_ip,
            'userAgent' => $row->user_agent,
            'status' => $row->status,
            'resultCode' => $row->result_code,
            'resultMsg' => $row->result_msg,
            'duration' => $row->duration,
            'createTime' => self::toIso($row->create_time),
        ];
    }

    // 错误日志行：snake_case -> camelCase
    private static function mapErrorRow(object $row): array
    {
        return [
            'id' => $row->id,
            'userId' => $row->user_id,
            'requestMethod' => $row->request_method,
            'requestUrl' => $row->request_url,
            'requestParams' => $row->request_params,
            'userIp' => $row->user_ip,
            'userAgent' => $row->user_agent,
            'exceptionName' => $row->exception_name,
            'exceptionMessage' => $row->exception_message,
            'exceptionStackTrace' => $row->exception_stack_trace,
            'processStatus' => $row->process_status,
            'createTime' => self::toIso($row->create_time),
        ];
    }

    // DB datetime -> ISO-8601 毫秒 + Z（与 PostService/ConfigService.toIso 完全一致，跨模块输出统一）
    private static function toIso(?string $dt): ?string
    {
        if (!$dt) {
            return null;
        }
        $t = strtotime($dt . ' UTC');
        $ms = 0;
        if (str_contains($dt, '.')) {
            $frac = substr(strrchr($dt, '.'), 1);
            $ms = (int) substr(str_pad($frac, 3, '0'), 0, 3);
        }
        return gmdate('Y-m-d\TH:i:s', $t) . sprintf('.%03dZ', $ms);
    }
}
