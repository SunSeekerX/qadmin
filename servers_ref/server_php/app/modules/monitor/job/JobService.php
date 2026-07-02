<?php

namespace app\modules\monitor\job;

use support\Db;
use app\common\Env;
use app\common\ApiException;

// 定时任务管理服务（CRUD + 日志），对齐 NestJS JobService。表 sys_job / mon_job_log，无 ORM 关系
// tenant_scope 列在共享 init.sql 的 sys_job 已存在；写入仍按列存在与否条件包含（兼容旧库），执行侧读取用 ?? '0' 兜底
class JobService
{
    private static ?bool $hasTenantScope = null;

    // 检测 job 表是否有 tenant_scope 列（seed 库无、完整库有），结果进程内缓存
    private static function hasTenantScope(): bool
    {
        if (self::$hasTenantScope === null) {
            try {
                self::$hasTenantScope = Db::schema()->hasColumn('sys_job', 'tenant_scope');
            } catch (\Throwable $e) {
                self::$hasTenantScope = false;
            }
        }
        return self::$hasTenantScope;
    }

    // ========== 任务 CRUD ==========

    public static function jobList(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('sys_job');
            if (!empty($filter['jobName'])) {
                $q->where('job_name', 'like', '%' . $filter['jobName'] . '%');
            }
            if (!empty($filter['jobGroup'])) {
                $q->where('job_group', $filter['jobGroup']);
            }
            if (!empty($filter['status'])) {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('create_time', 'asc')->offset($skip)->limit($take)->get()->all();
        return ['rows' => array_map([self::class, 'mapJob'], $rows), 'total' => $total];
    }

    public static function oneJob(int $jobId): ?array
    {
        $row = Db::table('sys_job')->where('job_id', $jobId)->first();
        return $row ? self::mapJob($row) : null;
    }

    // 取原始行（执行一次用，需 invoke_target/concurrent/tenant_scope 物理列名）
    public static function rawJob(int $jobId): ?object
    {
        return Db::table('sys_job')->where('job_id', $jobId)->first();
    }

    public static function addJob(array $dto, string $operator): void
    {
        self::assertHandler($dto['invokeTarget'] ?? '');
        $now = gmdate('Y-m-d H:i:s');
        $row = self::toRow($dto);
        $row['create_by'] = $operator;
        $row['update_by'] = $operator;
        $row['create_time'] = $now;
        $row['update_time'] = $now;
        Db::table('sys_job')->insert($row);
    }

    public static function updateJob(array $dto, string $operator): void
    {
        $jobId = (int) ($dto['jobId'] ?? 0);
        if (!$jobId) {
            throw new ApiException('参数校验失败', 400);
        }
        self::assertHandler($dto['invokeTarget'] ?? '');
        $row = self::toRow($dto);
        $row['update_by'] = $operator;
        $row['update_time'] = gmdate('Y-m-d H:i:s');
        Db::table('sys_job')->where('job_id', $jobId)->update($row);
    }

    public static function deleteJob(array $jobIds): void
    {
        $ids = array_values(array_filter(array_map('intval', $jobIds), fn ($v) => $v > 0));
        if ($ids) {
            Db::table('sys_job')->whereIn('job_id', $ids)->delete();
        }
    }

    public static function changeStatus(int $jobId, string $status, string $operator): void
    {
        Db::table('sys_job')->where('job_id', $jobId)->update([
            'status' => $status,
            'update_by' => $operator,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // dto -> 物理列（不含主键/审计/时间）。tenant_scope 仅列存在时写入
    private static function toRow(array $dto): array
    {
        $row = [
            'job_name' => (string) ($dto['jobName'] ?? ''),
            'job_group' => (string) ($dto['jobGroup'] ?? 'DEFAULT'),
            'invoke_target' => (string) ($dto['invokeTarget'] ?? ''),
            'cron_expression' => (string) ($dto['cronExpression'] ?? ''),
            'misfire_policy' => (string) ($dto['misfirePolicy'] ?? '3'),
            'concurrent' => (string) ($dto['concurrent'] ?? '1'),
            'status' => (string) ($dto['status'] ?? '0'),
            'remark' => (string) ($dto['remark'] ?? ''),
        ];
        if (self::hasTenantScope() && isset($dto['tenantScope'])) {
            $row['tenant_scope'] = (string) $dto['tenantScope'];
        }
        return $row;
    }

    // invoke_target 必须是已注册 handler（对齐 NestJS analysisinvokeTarget）
    private static function assertHandler(string $invokeTarget): void
    {
        if ($invokeTarget === '' || !JobHandlers::has($invokeTarget)) {
            throw new ApiException('调用目标未注册: ' . $invokeTarget);
        }
    }

    private static function mapJob(object $r): array
    {
        return [
            'jobId' => $r->job_id,
            'jobName' => $r->job_name,
            'jobGroup' => $r->job_group,
            'invokeTarget' => $r->invoke_target,
            'cronExpression' => $r->cron_expression,
            'misfirePolicy' => $r->misfire_policy,
            'concurrent' => $r->concurrent,
            'status' => $r->status,
            'tenantScope' => $r->tenant_scope ?? '0',
            'createTime' => self::toIso($r->create_time ?? null),
            'updateTime' => self::toIso($r->update_time ?? null),
            'createBy' => $r->create_by ?? '',
            'updateBy' => $r->update_by ?? '',
            'remark' => $r->remark ?? '',
        ];
    }

    // ========== 任务日志 ==========

    public static function jobLogList(array $filter, $params, int $skip, int $take): array
    {
        $build = function () use ($filter, $params) {
            $q = Db::table('mon_job_log');
            if (!empty($filter['jobName'])) {
                $q->where('job_name', 'like', '%' . $filter['jobName'] . '%');
            }
            if (!empty($filter['jobGroup'])) {
                $q->where('job_group', $filter['jobGroup']);
            }
            if (!empty($filter['status'])) {
                $q->where('status', $filter['status']);
            }
            if (is_array($params)) {
                // 业务时区日界转 UTC（Env::bizDateRange），begin/end 各自可选、右闭
                [$lo, $hi] = Env::bizDateRange($params['beginTime'] ?? null, $params['endTime'] ?? null);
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
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('create_time', 'asc')->offset($skip)->limit($take)->get()->all();
        return ['rows' => array_map([self::class, 'mapLog'], $rows), 'total' => $total];
    }

    public static function cleanJobLog(): void
    {
        Db::table('mon_job_log')->delete();
    }

    public static function deleteJobLog(array $ids): void
    {
        $ids = array_values(array_filter(array_map('intval', $ids), fn ($v) => $v > 0));
        if ($ids) {
            Db::table('mon_job_log')->whereIn('job_log_id', $ids)->delete();
        }
    }

    private static function mapLog(object $r): array
    {
        return [
            'jobLogId' => $r->job_log_id,
            'jobName' => $r->job_name,
            'jobGroup' => $r->job_group,
            'invokeTarget' => $r->invoke_target,
            'jobMessage' => $r->job_message,
            'status' => $r->status,
            'exceptionInfo' => $r->exception_info,
            'createTime' => self::toIso($r->create_time ?? null),
        ];
    }

    // DB 存 UTC，strtotime 后缀 ' UTC' 避免被进程时区二次偏移
    private static function toIso(?string $dt): ?string
    {
        return $dt ? gmdate('Y-m-d\TH:i:s', strtotime($dt . ' UTC')) . '.000Z' : null;
    }
}
