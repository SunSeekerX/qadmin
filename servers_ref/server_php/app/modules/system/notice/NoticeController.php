<?php

namespace app\modules\system\notice;

use support\Response;
use support\Redis;
use app\common\Request;
use app\common\Result;
use app\common\Pagination;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\RepeatSubmit;
use app\common\attributes\OperLog;

// 通知公告控制器（薄壳）。对齐 server/src/modules/system/notice/notice.controller.ts
class NoticeController
{
    // 新增公告
    #[RepeatSubmit]
    #[RequiresPermissions('system:notice:add')]
    #[OperLog(title: '通知公告', businessType: BusinessType::INSERT)]
    public function add(Request $request): Response
    {
        $dto = self::bodyDto($request);
        // 对齐 NestJS 实体：noticeTitle/noticeType @IsString（必填），status @IsString
        if (!is_string($request->post('noticeTitle'))) {
            throw new ApiException('noticeTitle must be a string', 400);
        }
        if (!is_string($request->post('noticeType'))) {
            throw new ApiException('noticeType must be a string', 400);
        }
        $dto['createBy'] = $dto['updateBy'] = self::userName($request->userId);
        NoticeService::addOrUpdate($dto);
        return Result::ok();
    }

    // 分页查询公告
    #[RequiresPermissions('system:notice:query')]
    public function list(Request $request): Response
    {
        $p = Pagination::of($request);
        // NestJS PaginationPipe：pageNum/pageSize 缺省时 take=0（不限制）。前端总会传，故仅边界
        $hasPaging = $request->get('pageNum') !== null && $request->get('pageSize') !== null;
        $limit = $hasPaging ? $p->pageSize : 0;
        $offset = $hasPaging ? $p->offset : 0;
        $req = [
            'noticeTitle' => $request->get('noticeTitle'),
            'createBy' => $request->get('createBy'),
            'noticeType' => $request->get('noticeType'),
        ];
        [$rows, $total] = NoticeService::list($req, $offset, $limit);
        return Result::page($rows, $total);
    }

    // 通过 id 查询公告（未找到返回 data:null）
    #[RequiresPermissions('system:notice:query')]
    public function one(Request $request, $noticeId): Response
    {
        return Result::data(NoticeService::findDetail((int) $noticeId));
    }

    // 更新公告
    #[RepeatSubmit]
    #[RequiresPermissions('system:notice:edit')]
    #[OperLog(title: '通知公告', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        $dto = self::bodyDto($request);
        $dto['noticeId'] = $request->post('noticeId');
        if (empty($dto['noticeId'])) {
            throw new ApiException('noticeId must be a number', 400);
        }
        $dto['updateBy'] = self::userName($request->userId);
        NoticeService::addOrUpdate($dto);
        return Result::ok();
    }

    // 删除公告（逗号分隔 id）
    #[RequiresPermissions('system:notice:remove')]
    #[OperLog(title: '通知公告', businessType: BusinessType::DELETE)]
    public function delete(Request $request, string $noticeIds): Response
    {
        NoticeService::delete(explode(',', $noticeIds));
        return Result::ok();
    }

    // 新增/修改 body 白名单（仅业务字段，createBy/updateBy 由 controller 覆盖）
    private static function bodyDto(Request $request): array
    {
        // 字段最大长度，对齐 NestJS @MaxLength(50)
        if (mb_strlen((string) ($request->post('noticeTitle') ?? '')) > 50) {
            throw new ApiException('noticeTitle 长度不能超过 50', 400);
        }
        return [
            'noticeTitle' => (string) ($request->post('noticeTitle') ?? ''),
            'noticeType' => (string) ($request->post('noticeType') ?? ''),
            'noticeContent' => $request->post('noticeContent'),
            'status' => (string) ($request->post('status') ?? '0'),
            'remark' => (string) ($request->post('remark') ?? ''),
        ];
    }

    // 从 Redis 取操作人名（对齐 NestJS UserInfoPipe，admin:userName:token:{uid}）
    private static function userName($userId): string
    {
        return (string) (Redis::get(RedisKeys::adminName($userId)) ?? '');
    }
}
