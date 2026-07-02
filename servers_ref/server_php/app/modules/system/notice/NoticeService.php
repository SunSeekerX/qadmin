<?php

namespace app\modules\system\notice;

use support\Db;
use app\common\ApiException;
use app\modules\system\tenant\TenantClause;

// 通知公告服务（无前缀表 notice，纯 CRUD）。逐行对齐 server/src/modules/system/notice/notice.service.ts
// 隔离表：读写经 TenantClause 加 tenant_id 过滤/落库（TENANT_ENABLE=false 时全部 no-op，seed 库无该列）
class NoticeService
{
    // 新增或编辑：有 noticeId 走更新（先校验存在），否则插入
    public static function addOrUpdate(array $dto): void
    {
        $noticeId = $dto['noticeId'] ?? null;
        $now = gmdate('Y-m-d H:i:s');
        if ($noticeId) {
            $exist = self::findById((int) $noticeId);
            if (!$exist) {
                throw new ApiException('公告不存在或不属于当前租户');
            }
            $q = Db::table('sys_notice')->where('notice_id', $noticeId);
            TenantClause::apply($q);
            $q->update([
                'notice_title' => $dto['noticeTitle'],
                'notice_type' => $dto['noticeType'],
                'notice_content' => $dto['noticeContent'] ?? null,
                'status' => $dto['status'],
                'remark' => $dto['remark'] ?? '',
                'update_by' => $dto['updateBy'] ?? '',
                'update_time' => $now,
            ]);
            return;
        }
        Db::table('sys_notice')->insert(TenantClause::stamp([
            'notice_title' => $dto['noticeTitle'],
            'notice_type' => $dto['noticeType'],
            'notice_content' => $dto['noticeContent'] ?? null,
            'status' => $dto['status'] ?? '0',
            'remark' => $dto['remark'] ?? '',
            'create_by' => $dto['createBy'] ?? '',
            'update_by' => $dto['updateBy'] ?? '',
            'create_time' => $now,
            'update_time' => $now,
        ]));
    }

    // 分页查询：6 列投影（不含 notice_content），title/createBy 模糊，type 精确
    public static function list(array $req, int $offset, int $limit): array
    {
        $q = Db::table('sys_notice');
        TenantClause::apply($q);
        if (!empty($req['noticeTitle'])) {
            $q->where('notice_title', 'like', '%' . $req['noticeTitle'] . '%');
        }
        if (!empty($req['createBy'])) {
            $q->where('create_by', 'like', '%' . $req['createBy'] . '%');
        }
        if (!empty($req['noticeType'])) {
            $q->where('notice_type', $req['noticeType']);
        }
        $total = (clone $q)->count();
        // NestJS take=0/缺省 => 不加 LIMIT（返回全部）
        if ($limit > 0) {
            $q->offset($offset)->limit($limit);
        }
        $rows = $q->get(['notice_id', 'notice_title', 'create_by', 'create_time', 'notice_type', 'status']);
        $list = array_map(fn ($r) => [
            'noticeId' => $r->notice_id,
            'noticeTitle' => $r->notice_title,
            'createBy' => $r->create_by,
            'createTime' => $r->create_time,
            'noticeType' => $r->notice_type,
            'status' => $r->status,
        ], $rows->all());
        return [$list, (int) $total];
    }

    // 通过 id 查询（原始行，供更新校验复用）
    public static function findById(int $noticeId): ?object
    {
        $q = Db::table('sys_notice')->where('notice_id', $noticeId);
        TenantClause::apply($q);
        return $q->first();
    }

    // 通过 id 查询（全量字段对外返回，version 不返回）
    public static function findDetail(int $noticeId): ?array
    {
        $r = self::findById($noticeId);
        if (!$r) {
            return null;
        }
        return [
            'noticeId' => $r->notice_id,
            'noticeTitle' => $r->notice_title,
            'noticeType' => $r->notice_type,
            'noticeContent' => $r->notice_content,
            'status' => $r->status,
            'createTime' => $r->create_time,
            'updateTime' => $r->update_time,
            'createBy' => $r->create_by,
            'updateBy' => $r->update_by,
            'remark' => $r->remark,
        ];
    }

    // 删除（硬删，WHERE notice_id IN）
    public static function delete(array $noticeIds): void
    {
        if (!$noticeIds) {
            return;
        }
        $q = Db::table('sys_notice')->whereIn('notice_id', $noticeIds);
        TenantClause::apply($q);
        $q->delete();
    }
}
