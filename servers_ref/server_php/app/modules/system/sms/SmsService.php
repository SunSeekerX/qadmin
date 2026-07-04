<?php

namespace app\modules\system\sms;

use support\Db;
use app\common\ApiException;
use app\common\Logger;

// 短信服务：静态方法 + query builder，关联在代码里拼，无 ORM 关系。逐行对齐 NestJS SmsService
// 无前缀表 sms_channel / sms_template / sms_log。channel<->template 程序关联（无 FK）
// 渠道密钥 api_key/api_secret 明文落库（与 NestJS 一致），但出参打码 ******（对齐 NestJS @Sensitive），编辑回传打码值时保持原值
class SmsService
{
    // 渠道列表/详情列：全列 camelCase 别名，排除 version（NestJS select:false 不返回）
    private const CHANNEL_COLS = 'id, signature, code, api_url AS apiUrl, api_key AS apiKey, api_secret AS apiSecret, '
        . 'status, create_time AS createTime, update_time AS updateTime, create_by AS createBy, update_by AS updateBy, remark';

    // 模板列表/详情列
    private const TEMPLATE_COLS = 'id, code, name, content, api_template_id AS apiTemplateId, channel_id AS channelId, '
        . 'status, create_time AS createTime, update_time AS updateTime, create_by AS createBy, update_by AS updateBy, remark';

    // 日志列表列（日志表不继承 BaseEntity，仅 create_time）
    private const LOG_COLS = 'id, channel_id AS channelId, template_id AS templateId, template_code AS templateCode, '
        . 'mobile, content, params, send_status AS sendStatus, error_msg AS errorMsg, create_time AS createTime';

    // ========== 发送（核心） ==========

    // 按模板编码发短信，落发送日志，返回 {success,error?}（供登录验证码等业务复用）
    public static function sendSms(string $mobile, string $templateCode, ?array $params = null): array
    {
        $template = Db::table('sms_template')->where('code', $templateCode)->where('status', '0')->first();
        if (!$template) {
            throw new ApiException('短信模板不存在或已停用');
        }
        $channel = Db::table('sms_channel')->where('id', (int) $template->channel_id)->where('status', '0')->first();
        if (!$channel) {
            throw new ApiException('短信渠道不存在或已停用');
        }

        $content = self::render($template->content, $params);
        try {
            // channel/template 转为发送器所需的 camelCase 数组（与 NestJS 实体字段对齐）
            $result = SmsSender::create((string) $channel->code)->send(self::channelToArray($channel), $mobile, $content, (string) $template->api_template_id, $params ?? []);
        } catch (\Throwable $e) {
            // 热路径外的管理操作，但 provider 异常不上抛：转成 {success:false,error}，仍落日志
            Logger::error('sms', (string) $e);
            $result = ['success' => false, 'error' => $e->getMessage()];
        }

        $error = $result['error'] ?? '';
        Db::table('sms_log')->insert([
            'channel_id' => (int) $channel->id,
            'template_id' => (int) $template->id,
            'template_code' => $templateCode,
            'mobile' => $mobile,
            'content' => $content,
            'params' => $params !== null ? json_encode($params, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) : null,
            'send_status' => $result['success'] ? '1' : '2',
            // error_msg varchar(512) 截断：按字符截 512（对齐 JS .slice，多字节差异见 gotcha）
            'error_msg' => mb_substr((string) $error, 0, 512),
            'create_time' => gmdate('Y-m-d H:i:s'),
        ]);
        return $result;
    }

    // 模板占位渲染：{word} 替换为 params[word]，缺失键保留字面量 {word}
    // 对齐 NestJS params[key]!==undefined：键存在即 String()。null 在 JS 为 'null'，PHP 显式特判保持一致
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
            $v = $params[$key];
            if ($v === null) {
                return 'null';
            }
            if (is_bool($v)) {
                return $v ? 'true' : 'false';
            }
            return (string) $v;
        }, $content);
    }

    // ========== 渠道 CRUD ==========

    // 新增渠道：显式写 create_time/update_time=UTC now，createBy/updateBy 落 DB 默认 ''
    public static function addChannel(array $dto): void
    {
        $now = gmdate('Y-m-d H:i:s');
        Db::table('sms_channel')->insert([
            'signature' => $dto['signature'],
            'code' => $dto['code'],
            'api_url' => $dto['apiUrl'],
            'api_key' => $dto['apiKey'],
            'api_secret' => $dto['apiSecret'],
            'status' => $dto['status'],
            'remark' => $dto['remark'],
            'create_time' => $now,
            'update_time' => $now,
        ]);
    }

    // 编辑渠道：存在性校验 -> 更新固定列集（remark 不更新，create_by/update_by 不动）
    public static function updateChannel(array $dto): void
    {
        $exist = Db::table('sms_channel')->where('id', $dto['id'])->first();
        if (!$exist) {
            throw new ApiException('渠道不存在');
        }
        Db::table('sms_channel')->where('id', $dto['id'])->update([
            'signature' => $dto['signature'],
            'code' => $dto['code'],
            'api_url' => $dto['apiUrl'],
            // 凭据子键留空/打码值则保持原值，避免把出参打码的 ****** 写回（对齐 NestJS isMaskedOrEmpty）
            'api_key' => self::isMaskedOrEmpty($dto['apiKey'] ?? null) ? $exist->api_key : $dto['apiKey'],
            'api_secret' => self::isMaskedOrEmpty($dto['apiSecret'] ?? null) ? $exist->api_secret : $dto['apiSecret'],
            'status' => $dto['status'],
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 删除渠道：DELETE WHERE id IN (...)，硬删除，无级联（无 FK）
    public static function deleteChannel(array $ids): void
    {
        $ids = array_values(array_filter($ids, fn ($v) => $v > 0));
        if ($ids) {
            Db::table('sms_channel')->whereIn('id', $ids)->delete();
        }
    }

    // 分页查询渠道：signature 模糊、status 精确，ORDER create_time ASC
    public static function channelList(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('sms_channel');
            if ($filter['signature'] !== '') {
                $q->where('signature', 'like', '%' . $filter['signature'] . '%');
            }
            if ($filter['status'] !== '') {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        if ($take <= 0) {
            // take=0 复刻 TypeORM LIMIT 0：返回空 rows，count 取真实值
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('create_time', 'asc')->offset($skip)->limit($take)->get(self::cols(self::CHANNEL_COLS))->all();
        return ['rows' => array_map([self::class, 'mapChannel'], $rows), 'total' => $total];
    }

    // 启用渠道列表：仅 id/signature/code，status=0，ORDER create_time ASC
    public static function channelEnabledList(): array
    {
        $rows = Db::table('sms_channel')->where('status', '0')->orderBy('create_time', 'asc')->get(['id', 'signature', 'code'])->all();
        return array_map(fn ($r) => ['id' => $r->id, 'signature' => $r->signature, 'code' => $r->code], $rows);
    }

    // 通过 id 查渠道详情；不存在返回 null
    public static function findChannelById(int $id): ?array
    {
        $row = Db::table('sms_channel')->where('id', $id)->first(self::cols(self::CHANNEL_COLS));
        return $row ? self::mapChannel($row) : null;
    }

    // ========== 模板 CRUD ==========

    // 新增模板：code 逻辑唯一查重 -> 插入
    public static function addTemplate(array $dto): void
    {
        $exist = Db::table('sms_template')->where('code', $dto['code'])->first();
        if ($exist) {
            throw new ApiException('模板编码已存在');
        }
        $now = gmdate('Y-m-d H:i:s');
        Db::table('sms_template')->insert([
            'code' => $dto['code'],
            'name' => $dto['name'],
            'content' => $dto['content'],
            'api_template_id' => $dto['apiTemplateId'],
            'channel_id' => $dto['channelId'],
            'status' => $dto['status'],
            'remark' => $dto['remark'],
            'create_time' => $now,
            'update_time' => $now,
        ]);
    }

    // 编辑模板：存在性校验 -> 更新固定列集（remark 不更新；NestJS 不再查 code 唯一，可与他行冲突）
    public static function updateTemplate(array $dto): void
    {
        $exist = Db::table('sms_template')->where('id', $dto['id'])->first();
        if (!$exist) {
            throw new ApiException('模板不存在');
        }
        Db::table('sms_template')->where('id', $dto['id'])->update([
            'code' => $dto['code'],
            'name' => $dto['name'],
            'content' => $dto['content'],
            'api_template_id' => $dto['apiTemplateId'],
            'channel_id' => $dto['channelId'],
            'status' => $dto['status'],
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 删除模板：硬删除，无级联
    public static function deleteTemplate(array $ids): void
    {
        $ids = array_values(array_filter($ids, fn ($v) => $v > 0));
        if ($ids) {
            Db::table('sms_template')->whereIn('id', $ids)->delete();
        }
    }

    // 分页查询模板：code 模糊、status 精确，ORDER create_time ASC
    public static function templateList(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('sms_template');
            if ($filter['code'] !== '') {
                $q->where('code', 'like', '%' . $filter['code'] . '%');
            }
            if ($filter['status'] !== '') {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('create_time', 'asc')->offset($skip)->limit($take)->get(self::cols(self::TEMPLATE_COLS))->all();
        return ['rows' => array_map([self::class, 'mapTemplate'], $rows), 'total' => $total];
    }

    // 通过 id 查模板详情；不存在返回 null
    public static function findTemplateById(int $id): ?array
    {
        $row = Db::table('sms_template')->where('id', $id)->first(self::cols(self::TEMPLATE_COLS));
        return $row ? self::mapTemplate($row) : null;
    }

    // ========== 日志 ==========

    // 分页查询发送日志：mobile 模糊、sendStatus 精确，ORDER id DESC（与渠道/模板 ASC 不同）
    public static function logList(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('sms_log');
            if ($filter['mobile'] !== '') {
                $q->where('mobile', 'like', '%' . $filter['mobile'] . '%');
            }
            if ($filter['sendStatus'] !== '') {
                $q->where('send_status', $filter['sendStatus']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('id', 'desc')->offset($skip)->limit($take)->get(self::cols(self::LOG_COLS))->all();
        return ['rows' => array_map([self::class, 'mapLog'], $rows), 'total' => $total];
    }

    // ========== 映射（snake -> camelCase JSON，时间转 ISO-8601 UTC） ==========

    private static function mapChannel(object $row): array
    {
        return [
            'id' => $row->id,
            'signature' => $row->signature,
            'code' => $row->code,
            'apiUrl' => $row->apiUrl,
            // 凭据出参打码（对齐 NestJS @Sensitive(password)）；编辑回传打码值时 updateChannel 保持原值
            'apiKey' => self::maskSecret($row->apiKey),
            'apiSecret' => self::maskSecret($row->apiSecret),
            'status' => $row->status,
            'createTime' => self::toIso($row->createTime),
            'updateTime' => self::toIso($row->updateTime),
            'createBy' => $row->createBy,
            'updateBy' => $row->updateBy,
            'remark' => $row->remark,
        ];
    }

    private static function mapTemplate(object $row): array
    {
        return [
            'id' => $row->id,
            'code' => $row->code,
            'name' => $row->name,
            'content' => $row->content,
            'apiTemplateId' => $row->apiTemplateId,
            'channelId' => $row->channelId,
            'status' => $row->status,
            'createTime' => self::toIso($row->createTime),
            'updateTime' => self::toIso($row->updateTime),
            'createBy' => $row->createBy,
            'updateBy' => $row->updateBy,
            'remark' => $row->remark,
        ];
    }

    private static function mapLog(object $row): array
    {
        return [
            'id' => $row->id,
            'channelId' => $row->channelId,
            'templateId' => $row->templateId,
            'templateCode' => $row->templateCode,
            'mobile' => $row->mobile,
            'content' => $row->content,
            'params' => $row->params,
            'sendStatus' => $row->sendStatus,
            'errorMsg' => $row->errorMsg,
            'createTime' => self::toIso($row->createTime),
        ];
    }

    // 把 DB 渠道行（snake_case stdClass）转发送器所需 camelCase 数组
    private static function channelToArray(object $row): array
    {
        return [
            'id' => (int) $row->id,
            'signature' => (string) $row->signature,
            'code' => (string) $row->code,
            'apiUrl' => (string) $row->api_url,
            'apiKey' => (string) $row->api_key,
            'apiSecret' => (string) $row->api_secret,
            'status' => (string) $row->status,
        ];
    }

    // 凭据出参打码：非空值整体替换为 ******（对齐 NestJS @Sensitive(password)）
    private static function maskSecret(?string $value): ?string
    {
        return ($value === null || $value === '') ? $value : '******';
    }

    // 打码值(纯 * 串)或留空视为「不修改」（对齐 NestJS isMaskedOrEmpty）
    private static function isMaskedOrEmpty(?string $value): bool
    {
        return $value === null || $value === '' || preg_match('/^\*+$/', $value) === 1;
    }

    // 把别名列字符串拆为数组传给 get()/first()（illuminate 解析 "col AS alias"）
    private static function cols(string $cols): array
    {
        return array_map('trim', explode(',', $cols));
    }

    // MySQL datetime(6)（UTC）-> ISO-8601 UTC，与其他模块 toIso 完全一致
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
