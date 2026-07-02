<?php

namespace app\biz\isay;

use app\common\ApiException;

// 随言请求体校验：复刻 class-validator 规则。content 必填 string；status 可选 string
// 校验失败 -> ApiException(msg, 400)（HTTP 400, body code 400）
class IsayDto
{
    // ReqAddIsayDto（= BizIsay 去 id）：content 必填 string；status 可选 string（service 缺省 '0'）
    public static function add(array $body): array
    {
        $content = $body['content'] ?? null;
        if (!is_string($content)) {
            throw new ApiException('content must be a string', 400);
        }
        $dto = ['content' => $content];
        if (array_key_exists('status', $body) && $body['status'] !== null) {
            if (!is_string($body['status'])) {
                throw new ApiException('status must be a string', 400);
            }
            $dto['status'] = $body['status'];
        }
        return $dto;
    }

    // ReqUpdateIsayDto（= BizIsay）：id 必填 number；content 必填 string；status 可选 string
    public static function update(array $body): array
    {
        $id = $body['id'] ?? null;
        if (!is_numeric($id)) {
            throw new ApiException('id must be a number conforming to the specified constraints', 400);
        }
        $content = $body['content'] ?? null;
        if (!is_string($content)) {
            throw new ApiException('content must be a string', 400);
        }
        $dto = ['id' => (int) $id, 'content' => $content];
        if (array_key_exists('status', $body) && $body['status'] !== null) {
            if (!is_string($body['status'])) {
                throw new ApiException('status must be a string', 400);
            }
            $dto['status'] = $body['status'];
        }
        return $dto;
    }

    // ParseIntPipe：路径标量必须是整数字符串，否则 400（复刻 NestJS 文案）
    public static function parseInt($v): int
    {
        if (is_int($v)) {
            return $v;
        }
        if (is_string($v) && preg_match('/^-?\d+$/', $v)) {
            return (int) $v;
        }
        throw new ApiException('Validation failed (numeric string is expected)', 400);
    }

    // DELETE /isay/:ids —— 逗号分隔字符串 -> int[]
    public static function parseIntArray(string $ids): array
    {
        $items = $ids === '' ? [] : explode(',', $ids);
        $out = [];
        foreach ($items as $item) {
            if (!is_numeric($item)) {
                throw new ApiException('Validation failed (numeric string is expected)', 400);
            }
            $out[] = (int) $item;
        }
        return $out;
    }
}
