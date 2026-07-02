<?php

namespace app\modules\monitor\job;

use support\Redis;
use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\RepeatSubmit;
use app\common\attributes\OperLog;

// 定时任务管理控制器（薄壳），对齐 NestJS JobController（@Controller('monitor')）
class JobController
{
    // ========== 任务 ==========

    #[RequiresPermissions('monitor:job:query')]
    public function list(Request $request): Response
    {
        [$skip, $take] = self::pager($request->get());
        $filter = [
            'jobName' => (string) $request->get('jobName', ''),
            'jobGroup' => (string) $request->get('jobGroup', ''),
            'status' => (string) $request->get('status', ''),
        ];
        $r = JobService::jobList($filter, $skip, $take);
        return Result::page($r['rows'], $r['total']);
    }

    #[RequiresPermissions('monitor:job:query')]
    public function one(Request $request, $jobId): Response
    {
        return Result::data(JobService::oneJob((int) $jobId));
    }

    #[RequiresPermissions('monitor:job:add')]
    #[RepeatSubmit]
    #[OperLog(title: '定时任务', businessType: BusinessType::INSERT)]
    public function add(Request $request): Response
    {
        JobService::addJob(self::dto($request), self::operator($request));
        return Result::ok();
    }

    #[RequiresPermissions('monitor:job:edit')]
    #[RepeatSubmit]
    #[OperLog(title: '定时任务', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        JobService::updateJob(self::dto($request), self::operator($request));
        return Result::ok();
    }

    // 执行一次：手动触发，不走分钟锁，但 JobHandlers::run 仍尊重 concurrent 运行锁
    #[RequiresPermissions('monitor:job:edit')]
    #[RepeatSubmit]
    public function run(Request $request): Response
    {
        $jobId = (int) $request->post('jobId', 0);
        $job = JobService::rawJob($jobId);
        if (!$job) {
            throw new ApiException('任务不存在');
        }
        if (!JobHandlers::has($job->invoke_target)) {
            throw new ApiException('该任务的 handler 未注册，无法执行');
        }
        $result = JobHandlers::run($job);
        if (($result['executed'] ?? false) !== true) {
            throw new ApiException((string) ($result['message'] ?? '任务未执行'));
        }
        if (($result['status'] ?? '1') !== '0') {
            throw new ApiException((string) ($result['message'] ?? '执行失败'));
        }
        return Result::ok();
    }

    #[RequiresPermissions('monitor:job:changeStatus')]
    #[RepeatSubmit]
    #[OperLog(title: '定时任务', businessType: BusinessType::UPDATE)]
    public function changeStatus(Request $request): Response
    {
        JobService::changeStatus((int) $request->post('jobId', 0), (string) $request->post('status', '0'), self::operator($request));
        return Result::ok();
    }

    #[RequiresPermissions('monitor:job:remove')]
    #[OperLog(title: '定时任务', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $jobIds): Response
    {
        JobService::deleteJob(explode(',', (string) $jobIds));
        return Result::ok();
    }

    #[RequiresPermissions('monitor:job:export')]
    #[RepeatSubmit]
    public function export(Request $request): Response
    {
        [$skip, $take] = self::pager($request->post());
        $filter = [
            'jobName' => (string) $request->post('jobName', ''),
            'jobGroup' => (string) $request->post('jobGroup', ''),
            'status' => (string) $request->post('status', ''),
        ];
        $r = JobService::jobList($filter, $skip, $take > 0 ? $take : 100000);
        return JobExcel::exportJobs($r['rows']);
    }

    // ========== 任务日志（仅鉴权，无独立权限，对齐 NestJS）==========

    #[RequiresPermissions('monitor:job:query')]
    public function logList(Request $request): Response
    {
        [$skip, $take] = self::pager($request->get());
        $filter = [
            'jobName' => (string) $request->get('jobName', ''),
            'jobGroup' => (string) $request->get('jobGroup', ''),
            'status' => (string) $request->get('status', ''),
        ];
        $r = JobService::jobLogList($filter, $request->get('params'), $skip, $take);
        return Result::page($r['rows'], $r['total']);
    }

    #[RequiresPermissions('monitor:job:remove')]
    public function logClean(Request $request): Response
    {
        JobService::cleanJobLog();
        return Result::ok();
    }

    #[RequiresPermissions('monitor:job:remove')]
    public function logDelete(Request $request, $jobLogIds): Response
    {
        JobService::deleteJobLog(explode(',', (string) $jobLogIds));
        return Result::ok();
    }

    #[RepeatSubmit]
    #[RequiresPermissions('monitor:job:export')]
    public function logExport(Request $request): Response
    {
        [$skip, $take] = self::pager($request->post());
        $filter = [
            'jobName' => (string) $request->post('jobName', ''),
            'jobGroup' => (string) $request->post('jobGroup', ''),
            'status' => (string) $request->post('status', ''),
        ];
        $r = JobService::jobLogList($filter, $request->post('params'), $skip, $take > 0 ? $take : 100000);
        return JobExcel::exportLogs($r['rows']);
    }

    // ========== 私有 ==========

    // 收集任务表单字段（add/update 共用）
    private static function dto(Request $request): array
    {
        return [
            'jobId' => $request->post('jobId'),
            'jobName' => $request->post('jobName'),
            'jobGroup' => $request->post('jobGroup'),
            'invokeTarget' => $request->post('invokeTarget'),
            'cronExpression' => $request->post('cronExpression'),
            'misfirePolicy' => $request->post('misfirePolicy'),
            'concurrent' => $request->post('concurrent'),
            'status' => $request->post('status'),
            'tenantScope' => $request->post('tenantScope'),
            'remark' => $request->post('remark'),
        ];
    }

    // 分页：take=pageSize（缺省 0，复刻 NestJS PaginationPipe LIMIT 0），skip=(pageNum-1)*take
    private static function pager($src): array
    {
        $src = is_array($src) ? $src : [];
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $take = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum > 0 ? ($pageNum - 1) * $take : 0;
        return [max(0, $skip), $take];
    }

    private static function operator(Request $request): string
    {
        $name = Redis::get(RedisKeys::adminName($request->userId));
        return ($name === null || $name === false) ? '' : (string) $name;
    }
}
