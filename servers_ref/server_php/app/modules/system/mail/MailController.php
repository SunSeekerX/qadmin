<?php

namespace app\modules\system\mail;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 邮件控制器（薄壳）：校验 + 调 Service。属性镜像 NestJS @RequiresPermissions/@Log（本模块无 @RepeatSubmit/@DataScope）
// 路由声明顺序对齐 NestJS MailController：字面路由先于参数路由
class MailController
{
    // ========== 账号 ==========

    // 分页查询账号：rows/total 摊平到顶层
    #[RequiresPermissions('system:mail-account:query')]
    public function accountList(Request $request): Response
    {
        [$filter, $skip, $take] = self::parseAccountQuery($request->get());
        $result = MailService::accountList($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 启用账号列表（模板下拉）：无 @RequiresPermissions，仅需登录；返回 {data:[{id,name,mail}]}
    public function accountEnabledList(Request $request): Response
    {
        return Result::data(MailService::accountEnabledList());
    }

    // 账号详情：不存在返回 data:null（不抛错）
    #[RequiresPermissions('system:mail-account:query')]
    public function accountDetail(Request $request, $id): Response
    {
        return Result::data(MailService::findAccountById((int) $id));
    }

    // 新增账号
    #[RequiresPermissions('system:mail-account:add')]
    #[OperLog(title: '邮箱账号', businessType: BusinessType::INSERT)]
    public function addAccount(Request $request): Response
    {
        $dto = self::validateAccountBody($request, false);
        MailService::addAccount($dto);
        return Result::ok();
    }

    // 编辑账号：存在性校验在 Service
    #[RequiresPermissions('system:mail-account:edit')]
    #[OperLog(title: '邮箱账号', businessType: BusinessType::UPDATE)]
    public function updateAccount(Request $request): Response
    {
        $dto = self::validateAccountBody($request, true);
        MailService::updateAccount($dto);
        return Result::ok();
    }

    // 删除账号：逗号分隔 id，硬删除
    #[RequiresPermissions('system:mail-account:remove')]
    public function deleteAccount(Request $request, $ids): Response
    {
        MailService::deleteAccount(array_map('intval', explode(',', (string) $ids)));
        return Result::ok();
    }

    // ========== 模板 ==========

    // 分页查询模板
    #[RequiresPermissions('system:mail-template:query')]
    public function templateList(Request $request): Response
    {
        [$filter, $skip, $take] = self::parseTemplateQuery($request->get());
        $result = MailService::templateList($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 模板详情：不存在返回 data:null
    #[RequiresPermissions('system:mail-template:query')]
    public function templateDetail(Request $request, $id): Response
    {
        return Result::data(MailService::findTemplateById((int) $id));
    }

    // 新增模板：code 唯一性在 Service 校验
    #[RequiresPermissions('system:mail-template:add')]
    #[OperLog(title: '邮件模板', businessType: BusinessType::INSERT)]
    public function addTemplate(Request $request): Response
    {
        $dto = self::validateTemplateBody($request, false);
        MailService::addTemplate($dto);
        return Result::ok();
    }

    // 编辑模板：无 code 唯一性再校验（对齐 NestJS quirk）
    #[RequiresPermissions('system:mail-template:edit')]
    #[OperLog(title: '邮件模板', businessType: BusinessType::UPDATE)]
    public function updateTemplate(Request $request): Response
    {
        $dto = self::validateTemplateBody($request, true);
        MailService::updateTemplate($dto);
        return Result::ok();
    }

    // 删除模板：逗号分隔 id，硬删除
    #[RequiresPermissions('system:mail-template:remove')]
    public function deleteTemplate(Request $request, $ids): Response
    {
        MailService::deleteTemplate(array_map('intval', explode(',', (string) $ids)));
        return Result::ok();
    }

    // ========== 日志 / 发送 ==========

    // 分页查询发送日志：ORDER BY id DESC
    #[RequiresPermissions('system:mail-log:query')]
    public function logList(Request $request): Response
    {
        [$filter, $skip, $take] = self::parseLogQuery($request->get());
        $result = MailService::logList($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 发送测试邮件：复用 system:mail-template:edit 权限；返回 {data:{success,error?}}
    #[RequiresPermissions('system:mail-template:edit')]
    #[OperLog(title: '邮件发送测试', businessType: BusinessType::OTHER)]
    public function sendTest(Request $request): Response
    {
        $to = $request->post('to');
        $templateCode = $request->post('templateCode');
        if (!is_string($to) || $to === '' || !is_string($templateCode) || $templateCode === '') {
            throw new ApiException('参数校验失败', 400);
        }
        $params = $request->post('params');
        if ($params !== null && !is_array($params)) {
            throw new ApiException('参数校验失败', 400);
        }
        return Result::data(MailService::send($to, $templateCode, $params));
    }

    // 校验账号请求体：mail/host 必填字符串，port 必填数字；其余 @IsOptional 缺省取 DB 默认值
    private static function validateAccountBody(Request $request, bool $isUpdate): array
    {
        $mail = $request->post('mail');
        $host = $request->post('host');
        $port = $request->post('port');
        if (!is_string($mail) || $mail === '' || !is_string($host) || !is_numeric($port)) {
            throw new ApiException('参数校验失败', 400);
        }
        $dto = [
            'name' => is_string($request->post('name')) ? $request->post('name') : '',
            'mail' => $mail,
            'username' => is_string($request->post('username')) ? $request->post('username') : '',
            'password' => is_string($request->post('password')) ? $request->post('password') : '',
            'host' => $host,
            'port' => (int) $port,
            'ssl' => is_string($request->post('ssl')) ? $request->post('ssl') : '1',
            'status' => is_string($request->post('status')) ? $request->post('status') : '0',
            'remark' => is_string($request->post('remark')) ? $request->post('remark') : '',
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

    // 校验模板请求体：code/title/content 必填字符串，accountId 必填数字
    private static function validateTemplateBody(Request $request, bool $isUpdate): array
    {
        $code = $request->post('code');
        $title = $request->post('title');
        $content = $request->post('content');
        $accountId = $request->post('accountId');
        if (!is_string($code) || $code === '' || !is_string($title) || !is_string($content) || !is_numeric($accountId)) {
            throw new ApiException('参数校验失败', 400);
        }
        $dto = [
            'code' => $code,
            'name' => is_string($request->post('name')) ? $request->post('name') : '',
            'nickname' => is_string($request->post('nickname')) ? $request->post('nickname') : '',
            'title' => $title,
            'content' => $content,
            'accountId' => (int) $accountId,
            'status' => is_string($request->post('status')) ? $request->post('status') : '0',
            'remark' => is_string($request->post('remark')) ? $request->post('remark') : '',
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

    // 账号 list 过滤 + 分页：status 仅在 truthy 时过滤（对齐 if (dto.status)）
    private static function parseAccountQuery($src): array
    {
        $src = is_array($src) ? $src : [];
        $filter = [
            'mail' => isset($src['mail']) ? (string) $src['mail'] : '',
            'status' => isset($src['status']) ? (string) $src['status'] : '',
        ];
        return [$filter, ...self::parsePage($src)];
    }

    // 模板 list 过滤 + 分页
    private static function parseTemplateQuery($src): array
    {
        $src = is_array($src) ? $src : [];
        $filter = [
            'code' => isset($src['code']) ? (string) $src['code'] : '',
            'status' => isset($src['status']) ? (string) $src['status'] : '',
        ];
        return [$filter, ...self::parsePage($src)];
    }

    // 日志 list 过滤 + 分页
    private static function parseLogQuery($src): array
    {
        $src = is_array($src) ? $src : [];
        $filter = [
            'toMail' => isset($src['toMail']) ? (string) $src['toMail'] : '',
            'sendStatus' => isset($src['sendStatus']) ? (string) $src['sendStatus'] : '',
        ];
        return [$filter, ...self::parsePage($src)];
    }

    // 分页计算：pageSize 缺省时 take=0（复刻 TypeORM take:0 -> 不加 LIMIT 返回全部）
    private static function parsePage(array $src): array
    {
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $pageSize = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;
        return [$skip, $pageSize];
    }
}
