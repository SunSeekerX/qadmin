<?php

namespace app\modules\system\sms;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 短信渠道/模板/日志 + 发送测试控制器（薄壳）：校验 + 调 Service。属性镜像 NestJS @RequiresPermissions/@Log
// 注意：DELETE channel/template 无 @Log（不落操作日志，与 add/update 不对称），故意不加
class SmsController
{
    // ========== 渠道 ==========

    // 分页查询渠道
    #[RequiresPermissions('system:sms-channel:query')]
    public function channelList(Request $request): Response
    {
        [$filter, $skip, $take] = self::parseChannelQuery($request->get());
        $result = SmsService::channelList($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 启用渠道列表（模板下拉），仅需登录无需具体权限；返回 {data:[{id,signature,code}]}
    public function channelEnabledList(Request $request): Response
    {
        return Result::data(SmsService::channelEnabledList());
    }

    // 渠道详情；不存在返回 data:null（不抛错）
    #[RequiresPermissions('system:sms-channel:query')]
    public function channelDetail(Request $request, $id): Response
    {
        return Result::data(SmsService::findChannelById((int) $id));
    }

    // 新增渠道：无查重/存在性校验（与 NestJS 一致）
    #[RequiresPermissions('system:sms-channel:add')]
    #[OperLog(title: '短信渠道', businessType: BusinessType::INSERT)]
    public function addChannel(Request $request): Response
    {
        $dto = self::validateChannelBody($request, false);
        SmsService::addChannel($dto);
        return Result::ok();
    }

    // 编辑渠道：存在性校验后更新固定列集（remark 不更新）
    #[RequiresPermissions('system:sms-channel:edit')]
    #[OperLog(title: '短信渠道', businessType: BusinessType::UPDATE)]
    public function updateChannel(Request $request): Response
    {
        $dto = self::validateChannelBody($request, true);
        SmsService::updateChannel($dto);
        return Result::ok();
    }

    // 删除渠道：逗号分隔 id，硬删除，无 oplog
    #[RequiresPermissions('system:sms-channel:remove')]
    public function deleteChannel(Request $request, $ids): Response
    {
        SmsService::deleteChannel(array_map('intval', explode(',', (string) $ids)));
        return Result::ok();
    }

    // ========== 模板 ==========

    // 分页查询模板
    #[RequiresPermissions('system:sms-template:query')]
    public function templateList(Request $request): Response
    {
        [$filter, $skip, $take] = self::parseTemplateQuery($request->get());
        $result = SmsService::templateList($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 模板详情；不存在返回 data:null
    #[RequiresPermissions('system:sms-template:query')]
    public function templateDetail(Request $request, $id): Response
    {
        return Result::data(SmsService::findTemplateById((int) $id));
    }

    // 新增模板：code 逻辑唯一（无 DB unique），查重后插入
    #[RequiresPermissions('system:sms-template:add')]
    #[OperLog(title: '短信模板', businessType: BusinessType::INSERT)]
    public function addTemplate(Request $request): Response
    {
        $dto = self::validateTemplateBody($request, false);
        SmsService::addTemplate($dto);
        return Result::ok();
    }

    // 编辑模板：存在性校验后更新固定列集（remark 不更新；不再查 code 唯一）
    #[RequiresPermissions('system:sms-template:edit')]
    #[OperLog(title: '短信模板', businessType: BusinessType::UPDATE)]
    public function updateTemplate(Request $request): Response
    {
        $dto = self::validateTemplateBody($request, true);
        SmsService::updateTemplate($dto);
        return Result::ok();
    }

    // 删除模板：硬删除，无 oplog
    #[RequiresPermissions('system:sms-template:remove')]
    public function deleteTemplate(Request $request, $ids): Response
    {
        SmsService::deleteTemplate(array_map('intval', explode(',', (string) $ids)));
        return Result::ok();
    }

    // ========== 日志 / 发送 ==========

    // 分页查询发送日志
    #[RequiresPermissions('system:sms-log:query')]
    public function logList(Request $request): Response
    {
        [$filter, $skip, $take] = self::parseLogQuery($request->get());
        $result = SmsService::logList($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 发送测试短信：复用 sms-template:edit 权限，businessType=other；失败也是 200（在 data.success）
    #[RequiresPermissions('system:sms-template:edit')]
    #[OperLog(title: '短信发送测试', businessType: BusinessType::OTHER)]
    public function sendTest(Request $request): Response
    {
        $mobile = $request->post('mobile');
        $templateCode = $request->post('templateCode');
        if (!is_string($mobile) || $mobile === '' || !is_string($templateCode) || $templateCode === '') {
            throw new ApiException('参数校验失败', 400);
        }
        $params = $request->post('params');
        $params = is_array($params) ? $params : null;
        return Result::data(SmsService::sendSms($mobile, $templateCode, $params));
    }

    // ========== 校验 / 解析（私有） ==========

    // 渠道体校验：code 必填字符串；其余可选字符串；isUpdate 时 id 必填 number
    private static function validateChannelBody(Request $request, bool $isUpdate): array
    {
        $code = $request->post('code');
        if (!is_string($code) || $code === '') {
            throw new ApiException('参数校验失败', 400);
        }
        $dto = [
            'signature' => self::optStr($request->post('signature')),
            'code' => $code,
            'apiUrl' => self::optStr($request->post('apiUrl')),
            'apiKey' => self::optStr($request->post('apiKey')),
            'apiSecret' => self::optStr($request->post('apiSecret')),
            'status' => self::optStr($request->post('status')),
            'remark' => self::optStr($request->post('remark')),
        ];
        if ($isUpdate) {
            $id = $request->post('id');
            if (!is_numeric($id)) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['id'] = (int) $id;
        }
        return $dto;
    }

    // 模板体校验：code/content 必填字符串，channelId 必填 number；isUpdate 时 id 必填
    private static function validateTemplateBody(Request $request, bool $isUpdate): array
    {
        $code = $request->post('code');
        $content = $request->post('content');
        $channelId = $request->post('channelId');
        if (!is_string($code) || $code === '' || !is_string($content) || $content === '' || !is_numeric($channelId)) {
            throw new ApiException('参数校验失败', 400);
        }
        $dto = [
            'code' => $code,
            'name' => self::optStr($request->post('name')),
            'content' => $content,
            'apiTemplateId' => self::optStr($request->post('apiTemplateId')),
            'channelId' => (int) $channelId,
            'status' => self::optStr($request->post('status')),
            'remark' => self::optStr($request->post('remark')),
        ];
        if ($isUpdate) {
            $id = $request->post('id');
            if (!is_numeric($id)) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['id'] = (int) $id;
        }
        return $dto;
    }

    // 可选字符串字段：非字符串视为缺省 ''（落 DB 默认值），对齐 NestJS @IsOptional
    private static function optStr($v): string
    {
        return is_string($v) ? $v : '';
    }

    // 渠道 list 过滤 + 分页：signature 模糊、status 精确
    private static function parseChannelQuery($src): array
    {
        $src = is_array($src) ? $src : [];
        $filter = [
            'signature' => isset($src['signature']) ? (string) $src['signature'] : '',
            'status' => isset($src['status']) ? (string) $src['status'] : '',
        ];
        return [$filter, ...self::pagination($src)];
    }

    // 模板 list 过滤 + 分页：code 模糊、status 精确
    private static function parseTemplateQuery($src): array
    {
        $src = is_array($src) ? $src : [];
        $filter = [
            'code' => isset($src['code']) ? (string) $src['code'] : '',
            'status' => isset($src['status']) ? (string) $src['status'] : '',
        ];
        return [$filter, ...self::pagination($src)];
    }

    // 日志 list 过滤 + 分页：mobile 模糊、sendStatus 精确
    private static function parseLogQuery($src): array
    {
        $src = is_array($src) ? $src : [];
        $filter = [
            'mobile' => isset($src['mobile']) ? (string) $src['mobile'] : '',
            'sendStatus' => isset($src['sendStatus']) ? (string) $src['sendStatus'] : '',
        ];
        return [$filter, ...self::pagination($src)];
    }

    // 分页：skip=pageNum?(pageNum-1)*pageSize:0；take=pageSize；缺省 take=0（复刻 TypeORM LIMIT 0 quirk）
    private static function pagination($src): array
    {
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $pageSize = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;
        return [$skip, $pageSize];
    }
}
