<?php

namespace app\modules\system\notify;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 站内信控制器（薄壳）：校验 + 调 Service。属性镜像 NestJS @RequiresPermissions/@Log
// 模板 5 接口需权限；我的消息 5 接口仅需登录（JWT），按 userId 强隔离
class NotifyController
{
    // ========== 模板管理 ==========

    // 分页查询模板
    #[RequiresPermissions('system:notify-template:query')]
    public function templateList(Request $request): Response
    {
        [$skip, $take] = self::parsePage($request->get());
        $src = is_array($request->get()) ? $request->get() : [];
        $filter = [
            'name' => isset($src['name']) ? (string) $src['name'] : '',
            'code' => isset($src['code']) ? (string) $src['code'] : '',
            'status' => isset($src['status']) ? (string) $src['status'] : '',
        ];
        $result = NotifyService::templateList($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 模板详情；不存在返回 data:null（不抛错）
    #[RequiresPermissions('system:notify-template:query')]
    public function templateDetail(Request $request, $id): Response
    {
        return Result::data(NotifyService::findTemplateById((int) $id));
    }

    // 新增模板
    #[RequiresPermissions('system:notify-template:add')]
    #[OperLog(title: '站内信模板', businessType: BusinessType::INSERT)]
    public function addTemplate(Request $request): Response
    {
        NotifyService::addTemplate(self::validateTemplateBody($request, false));
        return Result::ok();
    }

    // 编辑模板
    #[RequiresPermissions('system:notify-template:edit')]
    #[OperLog(title: '站内信模板', businessType: BusinessType::UPDATE)]
    public function updateTemplate(Request $request): Response
    {
        NotifyService::updateTemplate(self::validateTemplateBody($request, true));
        return Result::ok();
    }

    // 删除模板：逗号分隔 id
    #[RequiresPermissions('system:notify-template:remove')]
    #[OperLog(title: '站内信模板', businessType: BusinessType::DELETE)]
    public function deleteTemplate(Request $request, $ids): Response
    {
        NotifyService::deleteTemplate(explode(',', (string) $ids));
        return Result::ok();
    }

    // 按模板发送站内信（测试）
    #[RequiresPermissions('system:notify-template:edit')]
    #[OperLog(title: '站内信发送测试', businessType: BusinessType::OTHER)]
    public function sendTest(Request $request): Response
    {
        $templateCode = $request->post('templateCode');
        $userId = $request->post('userId');
        if (!is_string($templateCode) || $templateCode === '' || !is_numeric($userId)) {
            throw new ApiException('参数校验失败', 400);
        }
        $params = $request->post('params');
        NotifyService::send($templateCode, (int) $userId, is_array($params) ? $params : null);
        return Result::ok();
    }

    // ========== 我的消息 ==========

    // 我的站内信分页
    public function myList(Request $request): Response
    {
        [$skip, $take] = self::parsePage($request->get());
        $src = is_array($request->get()) ? $request->get() : [];
        $readStatus = isset($src['readStatus']) ? (string) $src['readStatus'] : '';
        $result = NotifyService::myList((int) $request->userId, $readStatus, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 未读数量
    public function unreadCount(Request $request): Response
    {
        return Result::data(NotifyService::unreadCount((int) $request->userId));
    }

    // 标记已读（body.ids）
    public function read(Request $request): Response
    {
        $ids = $request->post('ids');
        NotifyService::markRead((int) $request->userId, is_array($ids) ? $ids : []);
        return Result::ok();
    }

    // 全部已读
    public function readAll(Request $request): Response
    {
        NotifyService::markAllRead((int) $request->userId);
        return Result::ok();
    }

    // 删除我的消息：逗号分隔 id
    public function deleteMessage(Request $request, $ids): Response
    {
        NotifyService::deleteMessage((int) $request->userId, explode(',', (string) $ids));
        return Result::ok();
    }

    // 解析分页：复刻 PaginationPipe，skip = pageNum?(pageNum-1)*pageSize:0，take = pageSize ?? 0
    private static function parsePage($src): array
    {
        $src = is_array($src) ? $src : [];
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $pageSize = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;
        return [$skip, $pageSize];
    }

    // 校验模板体：whitelist 取 DTO 字段，必填 name/code/content，可选 nickname/type/status/remark 带默认；isUpdate 时 id 必填
    private static function validateTemplateBody(Request $request, bool $isUpdate): array
    {
        $name = $request->post('name');
        $code = $request->post('code');
        $content = $request->post('content');
        if (!is_string($name) || $name === ''
            || !is_string($code) || $code === ''
            || !is_string($content) || $content === '') {
            throw new ApiException('参数校验失败', 400);
        }
        $nickname = $request->post('nickname');
        $type = $request->post('type');
        $status = $request->post('status');
        $remark = $request->post('remark');
        $dto = [
            'name' => $name,
            'code' => $code,
            'content' => $content,
            'nickname' => is_string($nickname) ? $nickname : '',
            'type' => is_string($type) && $type !== '' ? $type : 'system',
            'status' => is_string($status) && $status !== '' ? $status : '0',
            'remark' => is_string($remark) ? $remark : '',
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
}
