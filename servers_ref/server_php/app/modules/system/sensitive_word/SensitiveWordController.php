<?php

namespace app\modules\system\sensitive_word;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 敏感词控制器（薄壳）：校验 + 调 Service。属性镜像 NestJS @RequiresPermissions/@Log
// test 无 @RequiresPermissions：任何已登录用户可调（AuthMiddleware 仍校验 JWT，PermissionMiddleware 无属性放行），不标 PublicRoute
class SensitiveWordController
{
    // 分页查询敏感词列表
    #[RequiresPermissions('system:sensitive-word:query')]
    public function list(Request $request): Response
    {
        [$filter, $skip, $take] = self::parseListQuery($request->get());
        $result = SensitiveWordService::list($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 检测文本是否含敏感词：要求登录但不校验权限。返回嵌套 data:{valid,words,replaced}
    public function test(Request $request): Response
    {
        $text = $request->post('text');
        if (!is_string($text)) {
            throw new ApiException('text must be a string', 400);
        }
        $words = SensitiveWordService::validate($text);
        return Result::data([
            'valid' => count($words) === 0,
            'words' => $words,
            'replaced' => SensitiveWordService::replace($text),
        ]);
    }

    // 敏感词详情；不存在返回 data:null（不抛错）
    #[RequiresPermissions('system:sensitive-word:query')]
    public function one(Request $request, $id): Response
    {
        return Result::data(SensitiveWordService::findById((int) $id));
    }

    // 新增敏感词
    #[RequiresPermissions('system:sensitive-word:add')]
    #[OperLog(title: '敏感词', businessType: BusinessType::INSERT)]
    public function add(Request $request): Response
    {
        SensitiveWordService::add(self::validateBody($request, false));
        return Result::ok();
    }

    // 编辑敏感词
    #[RequiresPermissions('system:sensitive-word:edit')]
    #[OperLog(title: '敏感词', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        SensitiveWordService::update(self::validateBody($request, true));
        return Result::ok();
    }

    // 删除敏感词：逗号分隔 id
    #[RequiresPermissions('system:sensitive-word:remove')]
    #[OperLog(title: '敏感词', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $ids): Response
    {
        SensitiveWordService::delete(explode(',', (string) $ids));
        return Result::ok();
    }

    // 校验请求体：word 必填字符串，status/remark 可选；isUpdate 时 id 必填（对齐 class-validator @IsString/@IsNumber）
    private static function validateBody(Request $request, bool $isUpdate): array
    {
        $word = $request->post('word');
        if (!is_string($word)) {
            throw new ApiException('word must be a string', 400);
        }
        // 字段最大长度，对齐 NestJS @MaxLength(64)
        if (mb_strlen($word) > 64) {
            throw new ApiException('word 长度不能超过 64', 400);
        }
        $status = $request->post('status');
        $remark = $request->post('remark');
        $dto = [
            'word' => $word,
            'status' => is_string($status) ? $status : '0',
            'remark' => is_string($remark) ? $remark : '',
        ];
        if ($isUpdate) {
            $id = $request->post('id');
            if (!is_numeric($id)) {
                throw new ApiException('id must be a number conforming to the specified constraints', 400);
            }
            $dto['id'] = (int) $id;
        }
        return $dto;
    }

    // 解析 list 过滤 + 分页：未传 pageNum/pageSize 时 take=0（复刻 PaginationPipe + TypeORM 无 LIMIT 语义）
    private static function parseListQuery($src): array
    {
        $src = is_array($src) ? $src : [];
        $filter = [
            'word' => isset($src['word']) ? (string) $src['word'] : '',
            'status' => isset($src['status']) ? (string) $src['status'] : '',
        ];
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $pageSize = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;
        $take = $pageSize;
        return [$filter, $skip, $take];
    }
}
