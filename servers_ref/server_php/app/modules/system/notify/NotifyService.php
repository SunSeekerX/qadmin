<?php

namespace app\modules\system\notify;

use support\Db;
use app\common\ApiException;

// 站内信服务：静态方法 + query builder，无 ORM 关系，模板快照冻结进 message。逐行对齐 NestJS NotifyService
// 表名为无前缀 notify_template / notify_message；本模块实体继承 BaseEntity（非租户），不叠加 tenant 过滤
class NotifyService
{
    // 模板行投影（不含 version：NestJS @VersionColumn select:false 不返回）
    private const TEMPLATE_COLS = ['id', 'name', 'code', 'nickname', 'content', 'type', 'status',
        'create_time', 'update_time', 'create_by', 'update_by', 'remark'];

    // 消息行投影（不含 version）
    private const MESSAGE_COLS = ['id', 'user_id', 'template_id', 'template_code', 'template_nickname',
        'template_content', 'template_type', 'read_status', 'read_time',
        'create_time', 'update_time', 'create_by', 'update_by', 'remark'];

    // 纯函数：模板渲染，{key} 替换为 params[key]，缺失保留占位（byte-for-byte 对齐 NestJS render）
    private static function render(string $content, ?array $params): string
    {
        if ($params === null) {
            return $content;
        }
        return preg_replace_callback('/\{(\w+)\}/', function ($m) use ($params) {
            $key = $m[1];
            // 缺失 key 保留原样占位；存在则 String(v)。DTO 限 string|number，stringVal 对齐 JS String()
            return array_key_exists($key, $params) ? self::stringVal($params[$key]) : '{' . $key . '}';
        }, $content);
    }

    // 对齐 JS String()：bool -> "true"/"false"，其它走 PHP 字符串转换（DTO 限 string|number，bool 仅防御）
    private static function stringVal($v): string
    {
        if (is_bool($v)) {
            return $v ? 'true' : 'false';
        }
        return (string) $v;
    }

    // ========== 发送（供其他业务调用） ==========

    // 按模板编码向单个用户发站内信。模板不存在/停用报错；落库快照后不做进程内推送（多 worker 下 EventEmitter 不跨进程，见 spec §8）
    public static function send(string $code, int $userId, ?array $params): void
    {
        $template = Db::table('notify_template')->where('code', $code)->where('status', '0')->first();
        if (!$template) {
            throw new ApiException("通知模板[{$code}]不存在或已停用");
        }
        $now = gmdate('Y-m-d H:i:s');
        Db::table('notify_message')->insert([
            'user_id' => $userId,
            'template_id' => $template->id,
            'template_code' => $code,
            'template_nickname' => $template->nickname,
            'template_content' => self::render($template->content, $params),
            'template_type' => $template->type,
            'read_status' => '0',
            'read_time' => null,
            'create_by' => '',
            'update_by' => '',
            'remark' => '',
            'create_time' => $now,
            'update_time' => $now,
        ]);
    }

    // 批量向多个用户发同一模板（无 HTTP 端点，供其它模块调用）；渲染一次复用，批量 INSERT 分片 1000
    public static function sendBatch(string $code, array $userIdArr, ?array $params): void
    {
        $template = Db::table('notify_template')->where('code', $code)->where('status', '0')->first();
        if (!$template) {
            throw new ApiException("通知模板[{$code}]不存在或已停用");
        }
        $ids = array_values(array_filter(array_map('intval', $userIdArr), fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        $now = gmdate('Y-m-d H:i:s');
        $content = self::render($template->content, $params);
        $rows = array_map(fn ($userId) => [
            'user_id' => $userId,
            'template_id' => $template->id,
            'template_code' => $code,
            'template_nickname' => $template->nickname,
            'template_content' => $content,
            'template_type' => $template->type,
            'read_status' => '0',
            'read_time' => null,
            'create_by' => '',
            'update_by' => '',
            'remark' => '',
            'create_time' => $now,
            'update_time' => $now,
        ], $ids);
        foreach (array_chunk($rows, 1000) as $chunk) {
            Db::table('notify_message')->insert($chunk);
        }
    }

    // ========== 我的消息 ==========

    // 我的站内信分页：where user_id 强隔离 + readStatus 精确，order id DESC，take=0 不加 LIMIT 返回全部
    public static function myList(int $userId, string $readStatus, int $skip, int $take): array
    {
        $build = function () use ($userId, $readStatus) {
            $q = Db::table('notify_message')->where('user_id', $userId);
            if ($readStatus !== '') {
                $q->where('read_status', $readStatus);
            }
            return $q;
        };
        $total = (int) $build()->count();
        $q = $build()->orderBy('id', 'desc');
        $rows = $take > 0 ? $q->offset($skip)->limit($take)->get(self::MESSAGE_COLS) : $q->get(self::MESSAGE_COLS);
        return ['rows' => array_map([self::class, 'messageToJson'], $rows->all()), 'total' => $total];
    }

    // 未读数量：COUNT WHERE user_id=? AND read_status='0'
    public static function unreadCount(int $userId): int
    {
        return (int) Db::table('notify_message')->where('user_id', $userId)->where('read_status', '0')->count();
    }

    // 标记已读（仅本人未读消息）：三重条件 id IN + user_id + read_status='0'，幂等。空 ids no-op
    public static function markRead(int $userId, array $idArr): void
    {
        $ids = array_values(array_filter(array_map('intval', $idArr), fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        $now = gmdate('Y-m-d H:i:s');
        Db::table('notify_message')
            ->whereIn('id', $ids)
            ->where('user_id', $userId)
            ->where('read_status', '0')
            ->update(['read_status' => '1', 'read_time' => $now, 'update_time' => $now]);
    }

    // 全部已读：WHERE user_id=? AND read_status='0'
    public static function markAllRead(int $userId): void
    {
        $now = gmdate('Y-m-d H:i:s');
        Db::table('notify_message')
            ->where('user_id', $userId)
            ->where('read_status', '0')
            ->update(['read_status' => '1', 'read_time' => $now, 'update_time' => $now]);
    }

    // 删除本人消息：DELETE WHERE id IN (?) AND user_id=?。空 ids no-op
    public static function deleteMessage(int $userId, array $idArr): void
    {
        $ids = array_values(array_filter(array_map('intval', $idArr), fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        Db::table('notify_message')->whereIn('id', $ids)->where('user_id', $userId)->delete();
    }

    // ========== 模板管理 ==========

    // 新增模板：按 code 软查重（无 unique 约束，并发可双插，保持 NestJS 现状），显式写时间 + version=1
    public static function addTemplate(array $dto): void
    {
        $exist = Db::table('notify_template')->where('code', $dto['code'])->first();
        if ($exist) {
            throw new ApiException('模板编码已存在');
        }
        $now = gmdate('Y-m-d H:i:s');
        Db::table('notify_template')->insert([
            'name' => $dto['name'],
            'code' => $dto['code'],
            'nickname' => $dto['nickname'],
            'content' => $dto['content'],
            'type' => $dto['type'],
            'status' => $dto['status'],
            'remark' => $dto['remark'],
            'create_by' => '',
            'update_by' => '',
            'create_time' => $now,
            'update_time' => $now,
        ]);
    }

    // 编辑模板：先查存在再 UPDATE，仅更新 6 列 + update_time（不更新 remark，对齐 TypeORM update()）
    public static function updateTemplate(array $dto): void
    {
        $exist = Db::table('notify_template')->where('id', $dto['id'])->first();
        if (!$exist) {
            throw new ApiException('模板不存在');
        }
        Db::table('notify_template')->where('id', $dto['id'])->update([
            'name' => $dto['name'],
            'code' => $dto['code'],
            'nickname' => $dto['nickname'],
            'content' => $dto['content'],
            'type' => $dto['type'],
            'status' => $dto['status'],
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 批量删除模板：DELETE WHERE id IN (?)。空 ids no-op
    public static function deleteTemplate(array $idArr): void
    {
        $ids = array_values(array_filter(array_map('intval', $idArr), fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        Db::table('notify_template')->whereIn('id', $ids)->delete();
    }

    // 分页查询模板：name/code 模糊、status 精确，order create_time ASC，take=0 不加 LIMIT 返回全部
    public static function templateList(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('notify_template');
            if ($filter['name'] !== '') {
                $q->where('name', 'like', '%' . $filter['name'] . '%');
            }
            if ($filter['code'] !== '') {
                $q->where('code', 'like', '%' . $filter['code'] . '%');
            }
            if ($filter['status'] !== '') {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        $q = $build()->orderBy('create_time', 'asc');
        $rows = $take > 0 ? $q->offset($skip)->limit($take)->get(self::TEMPLATE_COLS) : $q->get(self::TEMPLATE_COLS);
        return ['rows' => array_map([self::class, 'templateToJson'], $rows->all()), 'total' => $total];
    }

    // 通过 id 查找模板（投影列）；不存在返回 null（对齐 findOneBy，不抛错）
    public static function findTemplateById(int $id): ?array
    {
        $row = Db::table('notify_template')->where('id', $id)->first(self::TEMPLATE_COLS);
        return $row ? self::templateToJson($row) : null;
    }

    // 模板行 snake_case -> camelCase，时间转 ISO-8601 UTC（.000Z），对齐 TypeORM Date.toJSON
    private static function templateToJson(object $row): array
    {
        return [
            'id' => $row->id,
            'name' => $row->name,
            'code' => $row->code,
            'nickname' => $row->nickname,
            'content' => $row->content,
            'type' => $row->type,
            'status' => $row->status,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // 消息行 snake_case -> camelCase，时间转 ISO-8601 UTC，read_time 为 null 时保留 null
    private static function messageToJson(object $row): array
    {
        return [
            'id' => $row->id,
            'userId' => $row->user_id,
            'templateId' => $row->template_id,
            'templateCode' => $row->template_code,
            'templateNickname' => $row->template_nickname,
            'templateContent' => $row->template_content,
            'templateType' => $row->template_type,
            'readStatus' => $row->read_status,
            'readTime' => self::toIso($row->read_time),
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // DB datetime -> ISO-8601 毫秒 + Z（与 PostService/DictService.toIso 完全一致），null/空返回 null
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
