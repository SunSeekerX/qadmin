<?php

namespace app\modules\system\mail;

use support\Db;
use app\common\ApiException;

// 邮件服务：静态方法 + query builder，account_id 程序关联（无 ORM 关系/外键）。逐行对齐 NestJS MailService
// 表名无前缀：mail_account / mail_template / mail_log（NestJS @Entity 显式命名，无 sys_ 前缀）；三表无 tenant_id，全局共享
class MailService
{
    // 账号 list/detail 列：全列别名转 camelCase，排除 version（NestJS @VersionColumn select:false）
    private const ACCOUNT_COLS = [
        'id', 'name', 'mail', 'username', 'password', 'host', 'port', 'ssl', 'status',
        'create_time AS createTime', 'update_time AS updateTime', 'create_by AS createBy', 'update_by AS updateBy', 'remark',
    ];

    // 模板 list/detail 列：排除 version；content(text) 在 list 也返回
    private const TEMPLATE_COLS = [
        'id', 'code', 'name', 'nickname', 'title', 'content', 'account_id AS accountId', 'status',
        'create_time AS createTime', 'update_time AS updateTime', 'create_by AS createBy', 'update_by AS updateBy', 'remark',
    ];

    // 日志列：无 version/update/by 字段
    private const LOG_COLS = [
        'id', 'account_id AS accountId', 'template_id AS templateId', 'template_code AS templateCode',
        'to_mail AS toMail', 'title', 'content', 'send_status AS sendStatus', 'error_msg AS errorMsg', 'create_time AS createTime',
    ];

    // ========== 发送 ==========

    // 按模板编码发邮件，落发送日志，返回 {success,error?}。模板/账号缺失或停用直接抛错（不落日志）
    public static function send(string $to, string $templateCode, ?array $params): array
    {
        $template = Db::table('mail_template')->where('code', $templateCode)->where('status', '0')->first();
        if (!$template) {
            throw new ApiException('邮件模板不存在或已停用');
        }
        $account = Db::table('mail_account')->where('id', (int) $template->account_id)->where('status', '0')->first();
        if (!$account) {
            throw new ApiException('邮箱账号不存在或已停用');
        }
        $title = self::render($template->title, $params);
        $content = self::render($template->content, $params);
        // 发送：transport 内部已捕获异常，绝不抛出
        $result = MailSender::sendMail($account, $to, $title, $content, (string) $template->nickname);
        // 落日志：无论成功失败都插入；create_time 无 DB 默认值，必须显式写（§6）
        Db::table('mail_log')->insert([
            'account_id' => (int) $account->id,
            'template_id' => (int) $template->id,
            'template_code' => $templateCode,
            'to_mail' => $to,
            'title' => $title,
            'content' => $content,
            'send_status' => $result['success'] ? '1' : '2',
            'error_msg' => mb_substr((string) ($result['error'] ?? ''), 0, 512),
            'create_time' => gmdate('Y-m-d H:i:s'),
        ]);
        return $result;
    }

    // 占位符替换：{key} -> String(params[key])；未知占位符保留字面 {key}；null 值替换为 "null"（对齐 NestJS String(null)）
    private static function render(string $content, ?array $params): string
    {
        if ($params === null) {
            return $content;
        }
        return preg_replace_callback('/\{(\w+)\}/', function ($m) use ($params) {
            $key = $m[1];
            if (!array_key_exists($key, $params)) {
                return $m[0];
            }
            $value = $params[$key];
            // NestJS String(null) -> "null"；String(true)/String(false) -> "true"/"false"
            if ($value === null) {
                return 'null';
            }
            if ($value === true) {
                return 'true';
            }
            if ($value === false) {
                return 'false';
            }
            return (string) $value;
        }, $content);
    }

    // ========== 账号 ==========

    // 新增账号：显式写 create_time/update_time=UTC now；create_by/update_by 不由本服务设置（DB 默认 ''）
    public static function addAccount(array $dto): void
    {
        $now = gmdate('Y-m-d H:i:s');
        Db::table('mail_account')->insert([
            'name' => $dto['name'],
            'mail' => $dto['mail'],
            'username' => $dto['username'],
            'password' => $dto['password'],
            'host' => $dto['host'],
            'port' => $dto['port'],
            'ssl' => $dto['ssl'],
            'status' => $dto['status'],
            'remark' => $dto['remark'],
            'create_time' => $now,
            'update_time' => $now,
        ]);
    }

    // 编辑账号：仅写这 9 列（不动 remark/create_*，对齐 NestJS update() 字段集）
    public static function updateAccount(array $dto): void
    {
        $exist = Db::table('mail_account')->where('id', $dto['id'])->first();
        if (!$exist) {
            throw new ApiException('账号不存在');
        }
        Db::table('mail_account')->where('id', $dto['id'])->update([
            'name' => $dto['name'],
            'mail' => $dto['mail'],
            'username' => $dto['username'],
            // 密码留空/打码值则保持原值，避免把出参打码的 ****** 写回（对齐 NestJS isMaskedOrEmpty）
            'password' => self::isMaskedOrEmpty($dto['password'] ?? null) ? $exist->password : $dto['password'],
            'host' => $dto['host'],
            'port' => $dto['port'],
            'ssl' => $dto['ssl'],
            'status' => $dto['status'],
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 删除账号：whereIn 单条 SQL 硬删除，无存在性校验，不级联模板/日志
    public static function deleteAccount(array $idArr): void
    {
        $ids = array_values(array_filter($idArr, fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        Db::table('mail_account')->whereIn('id', $ids)->delete();
    }

    // 账号分页：mail LIKE，status 仅 truthy 时过滤，ORDER BY create_time ASC；take==0 不加 LIMIT 返回全部
    public static function accountList(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('mail_account');
            if (!empty($filter['mail'])) {
                $q->where('mail', 'like', '%' . $filter['mail'] . '%');
            }
            if (!empty($filter['status'])) {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        $rowsQuery = $build()->orderBy('create_time', 'asc');
        if ($take > 0) {
            $rowsQuery->offset($skip)->limit($take);
        }
        $rows = $rowsQuery->get(self::ACCOUNT_COLS)->all();
        return ['rows' => array_map([self::class, 'mapRow'], $rows), 'total' => $total];
    }

    // 启用账号下拉：仅 id/name/mail，status='0'，ORDER BY create_time ASC
    public static function accountEnabledList(): array
    {
        $rows = Db::table('mail_account')->where('status', '0')->orderBy('create_time', 'asc')
            ->get(['id', 'name', 'mail'])->all();
        return array_map(fn ($r) => ['id' => $r->id, 'name' => $r->name, 'mail' => $r->mail], $rows);
    }

    // 账号详情：全列（排除 version）；不存在返回 null
    public static function findAccountById(int $id): ?array
    {
        $row = Db::table('mail_account')->where('id', $id)->first(self::ACCOUNT_COLS);
        return $row ? self::mapRow($row) : null;
    }

    // ========== 模板 ==========

    // 新增模板：code 唯一性在代码校验（idx_code 非唯一，并发可重复，对齐 NestJS 不做防御）
    public static function addTemplate(array $dto): void
    {
        $exist = Db::table('mail_template')->where('code', $dto['code'])->first();
        if ($exist) {
            throw new ApiException('模板编码已存在');
        }
        $now = gmdate('Y-m-d H:i:s');
        Db::table('mail_template')->insert([
            'code' => $dto['code'],
            'name' => $dto['name'],
            'nickname' => $dto['nickname'],
            'title' => $dto['title'],
            'content' => $dto['content'],
            'account_id' => $dto['accountId'],
            'status' => $dto['status'],
            'remark' => $dto['remark'],
            'create_time' => $now,
            'update_time' => $now,
        ]);
    }

    // 编辑模板：仅写这 8 列；无 code 唯一性再校验（对齐 NestJS quirk，可经 PUT 制造重复 code）
    public static function updateTemplate(array $dto): void
    {
        $exist = Db::table('mail_template')->where('id', $dto['id'])->first();
        if (!$exist) {
            throw new ApiException('模板不存在');
        }
        Db::table('mail_template')->where('id', $dto['id'])->update([
            'code' => $dto['code'],
            'name' => $dto['name'],
            'nickname' => $dto['nickname'],
            'title' => $dto['title'],
            'content' => $dto['content'],
            'account_id' => $dto['accountId'],
            'status' => $dto['status'],
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 删除模板：whereIn 单条 SQL 硬删除
    public static function deleteTemplate(array $idArr): void
    {
        $ids = array_values(array_filter($idArr, fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        Db::table('mail_template')->whereIn('id', $ids)->delete();
    }

    // 模板分页：code LIKE，status 仅 truthy 时过滤，ORDER BY create_time ASC
    public static function templateList(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('mail_template');
            if (!empty($filter['code'])) {
                $q->where('code', 'like', '%' . $filter['code'] . '%');
            }
            if (!empty($filter['status'])) {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        $rowsQuery = $build()->orderBy('create_time', 'asc');
        if ($take > 0) {
            $rowsQuery->offset($skip)->limit($take);
        }
        $rows = $rowsQuery->get(self::TEMPLATE_COLS)->all();
        return ['rows' => array_map([self::class, 'mapRow'], $rows), 'total' => $total];
    }

    // 模板详情：全列（排除 version）；不存在返回 null
    public static function findTemplateById(int $id): ?array
    {
        $row = Db::table('mail_template')->where('id', $id)->first(self::TEMPLATE_COLS);
        return $row ? self::mapRow($row) : null;
    }

    // ========== 日志 ==========

    // 日志分页：to_mail LIKE，send_status 仅 truthy 时过滤，ORDER BY id DESC（不同于账号/模板的 create_time ASC）
    public static function logList(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('mail_log');
            if (!empty($filter['toMail'])) {
                $q->where('to_mail', 'like', '%' . $filter['toMail'] . '%');
            }
            if (!empty($filter['sendStatus'])) {
                $q->where('send_status', $filter['sendStatus']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        $rowsQuery = $build()->orderBy('id', 'desc');
        if ($take > 0) {
            $rowsQuery->offset($skip)->limit($take);
        }
        $rows = $rowsQuery->get(self::LOG_COLS)->all();
        return ['rows' => array_map([self::class, 'mapRow'], $rows), 'total' => $total];
    }

    // stdClass -> 关联数组；时间列已在 SELECT 别名为 camelCase，此处转 ISO-8601 UTC（.000Z）对齐 TypeORM Date.toJSON
    private static function mapRow(object $row): array
    {
        $arr = (array) $row;
        foreach (['createTime', 'updateTime'] as $col) {
            if (array_key_exists($col, $arr)) {
                $arr[$col] = self::toIso($arr[$col]);
            }
        }
        // SMTP 密码出参打码（仅账号行带 password 列；对齐 NestJS @Sensitive(password)），编辑回传打码值时 updateAccount 保持原值
        if (array_key_exists('password', $arr) && $arr['password'] !== null && $arr['password'] !== '') {
            $arr['password'] = '******';
        }
        return $arr;
    }

    // 打码值(纯 * 串)或留空视为「不修改」（对齐 NestJS isMaskedOrEmpty）
    private static function isMaskedOrEmpty(?string $value): bool
    {
        return $value === null || $value === '' || preg_match('/^\*+$/', $value) === 1;
    }

    // DB datetime -> ISO-8601 毫秒 + Z（与 PostService/DictService.toIso 一致）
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
