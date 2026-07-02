<?php

namespace app\biz\isay;

use support\Db;

// 随言服务：静态方法 + query builder，逐行对齐 NestJS IsayService
// 表 biz_isay 无 tenant_id —— 全局共享，永不叠加租户过滤
class IsayService
{
    // 后台读响应列（含 BaseEntity 字段，对齐 NestJS 实体投影）
    private const COLS = ['create_time', 'update_time', 'create_by', 'update_by', 'remark', 'id', 'content', 'status'];
    // 公开读投影列：仅 id/content/createTime
    private const PUBLIC_COLS = ['id', 'content', 'create_time'];

    // 新增：status 缺省 '0'，create_by/update_by = 当前用户名，时间 UTC now
    public static function add(array $dto, string $userName): void
    {
        $now = gmdate('Y-m-d H:i:s');
        Db::table('biz_isay')->insert([
            'content' => $dto['content'],
            'status' => $dto['status'] ?? '0',
            'create_time' => $now,
            'update_time' => $now,
            'create_by' => $userName,
            'update_by' => $userName,
            'remark' => '',
        ]);
    }

    // 更新：只改 content/status/update_by + update_time=now（对齐 NestJS update 的字段集）
    public static function update(array $dto, string $userName): void
    {
        $update = [
            'content' => $dto['content'],
            'update_by' => $userName,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ];
        if (array_key_exists('status', $dto)) {
            $update['status'] = $dto['status'];
        }
        Db::table('biz_isay')->where('id', $dto['id'])->update($update);
    }

    // 后台分页：status/keyword(content like) 过滤，order create_time DESC；take=0 -> 不加 LIMIT
    public static function list(?string $status, ?string $keyword, int $skip, int $take): array
    {
        $build = function () use ($status, $keyword) {
            $q = Db::table('biz_isay');
            if ($status !== null && $status !== '') {
                $q->where('status', $status);
            }
            if ($keyword !== null && $keyword !== '') {
                $q->where('content', 'like', '%' . $keyword . '%');
            }
            return $q;
        };
        $total = (int) $build()->count();
        $q = $build()->orderBy('create_time', 'desc');
        if ($take > 0) {
            $q->offset(max(0, $skip))->limit($take);
        }
        $rows = $q->get(self::COLS)->all();
        return ['rows' => array_map([self::class, 'mapRow'], $rows), 'total' => $total];
    }

    // 公开分页：固定 status='0'，keyword(content like) 过滤，投影 id/content/createTime，order create_time DESC
    public static function publicList(?string $keyword, int $skip, int $take): array
    {
        $build = function () use ($keyword) {
            $q = Db::table('biz_isay')->where('status', '0');
            if ($keyword !== null && $keyword !== '') {
                $q->where('content', 'like', '%' . $keyword . '%');
            }
            return $q;
        };
        $total = (int) $build()->count();
        $q = $build()->orderBy('create_time', 'desc');
        if ($take > 0) {
            $q->offset(max(0, $skip))->limit($take);
        }
        $rows = $q->get(self::PUBLIC_COLS)->all();
        return ['rows' => array_map([self::class, 'mapPublicRow'], $rows), 'total' => $total];
    }

    // 详情；不存在返回 null（对齐 NestJS findOneBy 返回 null）
    public static function findById(int $id): ?array
    {
        $row = Db::table('biz_isay')->where('id', $id)->first(self::COLS);
        return $row ? self::mapRow($row) : null;
    }

    // 批量删除：空数组不删，一条 SQL（WHERE id IN）
    public static function delete(array $ids): void
    {
        if (!$ids) {
            return;
        }
        Db::table('biz_isay')->whereIn('id', $ids)->delete();
    }

    // 完整行：snake -> camel，时间 ISO-8601 UTC
    private static function mapRow(object $row): array
    {
        return [
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
            'id' => (int) $row->id,
            'content' => $row->content,
            'status' => $row->status,
        ];
    }

    // 公开投影行：仅 id/content/createTime
    private static function mapPublicRow(object $row): array
    {
        return [
            'id' => (int) $row->id,
            'content' => $row->content,
            'createTime' => self::toIso($row->create_time),
        ];
    }

    // DB datetime -> ISO-8601 毫秒 + Z（对齐 JS Date.toJSON），与各模块 toIso 一致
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
