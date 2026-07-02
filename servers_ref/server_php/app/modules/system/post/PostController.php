<?php

namespace app\modules\system\post;

use support\Redis;
use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RepeatSubmit;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 岗位管理控制器（薄壳）：校验 + 取 userName + 调 Service。属性镜像 NestJS @RequiresPermissions/@Log/@RepeatSubmit
class PostController
{
    // 新增岗位：查重 -> createBy/updateBy=当前 userName -> 插入
    #[RepeatSubmit]
    #[RequiresPermissions('system:post:add')]
    #[OperLog(title: '岗位管理', businessType: BusinessType::INSERT)]
    public function add(Request $request): Response
    {
        $dto = self::validateBody($request, false);
        if (PostService::findByPostCode($dto['postCode'])) {
            throw new ApiException('岗位编码已存在，请更换');
        }
        $userName = self::currentUserName($request);
        $dto['createBy'] = $dto['updateBy'] = $userName;
        PostService::addOrUpdate($dto);
        return Result::ok();
    }

    // 分页查询岗位列表
    #[RequiresPermissions('system:post:query')]
    public function list(Request $request): Response
    {
        [$filter, $skip, $take] = self::parseListQuery($request, $request->get());
        $result = PostService::list($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 通过 id 查询岗位；不存在返回 data:null（不抛错）
    #[RequiresPermissions('system:post:query')]
    public function one(Request $request, $postId): Response
    {
        $post = PostService::findById((int) $postId);
        return Result::data($post);
    }

    // 修改岗位：updateBy=当前 userName -> 存在性校验后更新
    #[RepeatSubmit]
    #[RequiresPermissions('system:post:edit')]
    #[OperLog(title: '岗位管理', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        $dto = self::validateBody($request, true);
        $dto['updateBy'] = self::currentUserName($request);
        PostService::addOrUpdate($dto);
        return Result::ok();
    }

    // 删除岗位：逗号分隔 id，租户范围内硬删除
    #[RequiresPermissions('system:post:remove')]
    #[OperLog(title: '岗位管理', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $postIds): Response
    {
        PostService::delete(explode(',', (string) $postIds));
        return Result::ok();
    }

    // 导出岗位：@Keep 等价，返回原始 xlsx 二进制不走 envelope；isSaveResponseData=false
    #[RepeatSubmit]
    #[RequiresPermissions('system:post:export')]
    #[OperLog(title: '岗位管理', businessType: BusinessType::EXPORT, saveResponse: false)]
    public function export(Request $request): Response
    {
        // 导出过滤条件在 body（POST），与 list 同形
        [$filter, $skip, $take] = self::parseListQuery($request, $request->post());
        $binary = PostService::exportXlsx($filter, $skip, $take);
        return new Response(200, [
            'Content-Type' => 'application/octet-stream',
            'Content-Disposition' => 'attachment; filename="post.xlsx"',
        ], $binary);
    }

    // 从 Redis 取当前用户名（对齐 NestJS UserInfoPipe 读 admin:userName:token:{userId}）
    private static function currentUserName(Request $request): string
    {
        $name = Redis::get(RedisKeys::adminName($request->userId));
        return ($name === null || $name === false) ? '' : (string) $name;
    }

    // 校验请求体：whitelist 取所需字段，必填校验，postSort 转 number；isUpdate 时 postId 必填
    private static function validateBody(Request $request, bool $isUpdate): array
    {
        $postCode = $request->post('postCode');
        $postName = $request->post('postName');
        $postSort = $request->post('postSort');
        $status = $request->post('status');
        if (!is_string($postCode) || $postCode === ''
            || !is_string($postName) || $postName === ''
            || !is_string($status) || $status === ''
            || !is_numeric($postSort)) {
            throw new ApiException('参数校验失败', 400);
        }
        // postName 禁含 <script>（对齐 NestJS 实体 @Matches(/^(?!.*<script)/i)）
        if (preg_match('/<script/i', $postName)) {
            throw new ApiException('postName 格式不正确', 400);
        }
        // 字段最大长度，对齐 NestJS @MaxLength
        if (mb_strlen($postCode) > 64) {
            throw new ApiException('postCode 长度不能超过 64', 400);
        }
        if (mb_strlen($postName) > 50) {
            throw new ApiException('postName 长度不能超过 50', 400);
        }
        $dto = [
            'postCode' => $postCode,
            'postName' => $postName,
            'postSort' => (int) $postSort,
            'status' => $status,
            'remark' => is_string($request->post('remark')) ? $request->post('remark') : '',
        ];
        if ($isUpdate) {
            $postId = $request->post('postId');
            if (!is_numeric($postId)) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['postId'] = (int) $postId;
        }
        return $dto;
    }

    // 解析 list 过滤 + 分页：pageSize 缺省时 take=0（复刻 TypeORM LIMIT 0 quirk），status 仅在 truthy 时过滤
    private static function parseListQuery(Request $request, $src): array
    {
        $src = is_array($src) ? $src : [];
        $filter = [
            'postCode' => isset($src['postCode']) ? (string) $src['postCode'] : '',
            'postName' => isset($src['postName']) ? (string) $src['postName'] : '',
            'status' => isset($src['status']) ? (string) $src['status'] : '',
        ];
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $pageSize = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;
        $take = $pageSize;
        return [$filter, $skip, $take];
    }
}
