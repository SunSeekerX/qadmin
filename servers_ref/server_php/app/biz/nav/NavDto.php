<?php

namespace app\biz\nav;

use app\common\ApiException;

// 导航请求体校验：复刻 class-validator 规则 + 完全一致的中文报错（whitelist:true 行为：只取白名单字段）
// transform:true 把字符串数字 -> number；校验失败 -> ApiException(msg, 400)（HTTP 400, code 400）
class NavDto
{
    // CreateCategoryDto：name 必填 2-50；sort 可选 number（缺省由 service 置 0）；remark 可选 string
    public static function createCategory(array $body): array
    {
        $name = $body['name'] ?? null;
        if (!is_string($name) || $name === '') {
            throw new ApiException('分类名称不能为空', 400);
        }
        if (self::len($name) < 2 || self::len($name) > 50) {
            throw new ApiException('分类名称长度必须在2-50个字符之间', 400);
        }
        $dto = ['name' => $name];
        if (array_key_exists('sort', $body) && $body['sort'] !== null) {
            $dto['sort'] = self::toNumber($body['sort']);
        }
        if (array_key_exists('remark', $body) && $body['remark'] !== null) {
            if (!is_string($body['remark'])) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['remark'] = $body['remark'];
        }
        return $dto;
    }

    // 更新分类（对齐 NestJS UpdateCategoryDto）：白名单只取 name/sort/remark，全部可选，提供才校验
    public static function updateCategory(array $body): array
    {
        $dto = [];
        if (array_key_exists('name', $body) && $body['name'] !== null) {
            $name = $body['name'];
            if (!is_string($name)) {
                throw new ApiException('分类名称长度必须在2-50个字符之间', 400);
            }
            if (self::len($name) < 2 || self::len($name) > 50) {
                throw new ApiException('分类名称长度必须在2-50个字符之间', 400);
            }
            $dto['name'] = $name;
        }
        if (array_key_exists('sort', $body) && $body['sort'] !== null) {
            $dto['sort'] = self::toNumber($body['sort']);
        }
        if (array_key_exists('remark', $body) && $body['remark'] !== null) {
            if (!is_string($body['remark'])) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['remark'] = $body['remark'];
        }
        return $dto;
    }

    // CreateWebsiteDto：name 必填 2-100；description 可选 2-200；url 必填且 isURL；color 可选 #RRGGBB；sort 可选；categoryId 必填 number；remark 可选 string
    public static function createWebsite(array $body): array
    {
        $name = $body['name'] ?? null;
        if (!is_string($name) || $name === '') {
            throw new ApiException('网站名称不能为空', 400);
        }
        if (self::len($name) < 2 || self::len($name) > 100) {
            throw new ApiException('网站名称长度必须在2-100个字符之间', 400);
        }
        $dto = ['name' => $name];

        if (array_key_exists('description', $body) && $body['description'] !== null) {
            $desc = $body['description'];
            if (!is_string($desc) || self::len($desc) < 2 || self::len($desc) > 200) {
                throw new ApiException('网站描述长度必须在2-200个字符之间', 400);
            }
            $dto['description'] = $desc;
        }

        $url = $body['url'] ?? null;
        if (!is_string($url) || $url === '') {
            throw new ApiException('网站链接不能为空', 400);
        }
        if (!self::isUrl($url)) {
            throw new ApiException('请输入有效的URL地址', 400);
        }
        $dto['url'] = $url;

        if (array_key_exists('color', $body) && $body['color'] !== null) {
            $dto['color'] = self::checkColor($body['color']);
        }

        if (array_key_exists('sort', $body) && $body['sort'] !== null) {
            $dto['sort'] = self::toNumber($body['sort']);
        }

        $categoryId = $body['categoryId'] ?? null;
        if ($categoryId === null || $categoryId === '') {
            throw new ApiException('分类ID不能为空', 400);
        }
        $dto['categoryId'] = self::toNumber($categoryId);
        if (array_key_exists('remark', $body) && $body['remark'] !== null) {
            if (!is_string($body['remark'])) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['remark'] = $body['remark'];
        }
        return $dto;
    }

    // UpdateWebsiteDto：全部可选；description 规则是 0-200（报错文案仍写 2-200，逐字保留）
    public static function updateWebsite(array $body): array
    {
        $dto = [];
        if (array_key_exists('name', $body) && $body['name'] !== null) {
            $name = $body['name'];
            if (!is_string($name) || self::len($name) < 2 || self::len($name) > 100) {
                throw new ApiException('网站名称长度必须在2-100个字符之间', 400);
            }
            $dto['name'] = $name;
        }
        if (array_key_exists('description', $body) && $body['description'] !== null) {
            $desc = $body['description'];
            if (!is_string($desc) || self::len($desc) > 200) {
                throw new ApiException('网站描述长度必须在2-200个字符之间', 400);
            }
            $dto['description'] = $desc;
        }
        if (array_key_exists('url', $body) && $body['url'] !== null) {
            $url = $body['url'];
            if (!is_string($url) || !self::isUrl($url)) {
                throw new ApiException('请输入有效的URL地址', 400);
            }
            $dto['url'] = $url;
        }
        if (array_key_exists('color', $body) && $body['color'] !== null) {
            $dto['color'] = self::checkColor($body['color']);
        }
        if (array_key_exists('sort', $body) && $body['sort'] !== null) {
            $dto['sort'] = self::toNumber($body['sort']);
        }
        if (array_key_exists('categoryId', $body) && $body['categoryId'] !== null) {
            $dto['categoryId'] = self::toNumber($body['categoryId']);
        }
        if (array_key_exists('remark', $body) && $body['remark'] !== null) {
            if (!is_string($body['remark'])) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['remark'] = $body['remark'];
        }
        return $dto;
    }

    // color：@Length(7,7) + @Matches(/^#[0-9A-Fa-f]{6}$/)
    private static function checkColor($color): string
    {
        if (!is_string($color) || self::len($color) !== 7) {
            throw new ApiException('颜色代码长度必须为7个字符', 400);
        }
        if (!preg_match('/^#[0-9A-Fa-f]{6}$/', $color)) {
            throw new ApiException('颜色代码格式不正确，例如: #FF0000', 400);
        }
        return $color;
    }

    // class-validator @Length 按 .length（UTF-16 码元）计数；这里用 mb_strlen 近似（基本多语言面字符等价）
    private static function len(string $s): int
    {
        return mb_strlen($s, 'UTF-8');
    }

    // transform @Type(()=>Number)：字符串数字 -> int/float，非数字 -> 400
    private static function toNumber($v): int|float
    {
        if (is_int($v) || is_float($v)) {
            return $v;
        }
        if (is_string($v) && is_numeric($v)) {
            return $v + 0;
        }
        throw new ApiException('参数校验失败', 400);
    }

    // ParseArrayPipe({ items:Number, separator:',' })：body 为 CSV 字符串或 JSON 数组 -> int[]
    public static function parseIntArray($raw): array
    {
        if (is_array($raw)) {
            $items = $raw;
        } elseif (is_string($raw)) {
            $items = $raw === '' ? [] : explode(',', $raw);
        } else {
            throw new ApiException('参数校验失败', 400);
        }
        $out = [];
        foreach ($items as $item) {
            if (is_int($item)) {
                $out[] = $item;
                continue;
            }
            if (is_numeric($item)) {
                $out[] = (int) $item;
                continue;
            }
            throw new ApiException('参数校验失败', 400);
        }
        return $out;
    }

    // ParseIntPipe：路径/标量必须是整数字符串，否则 400（复刻 NestJS 文案）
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

    // 复刻 validator.js isURL 默认语义：require_protocol:false, require_tld:true, allow_underscores:false
    // 默认协议白名单 http/https/ftp；拒绝纯主机无 TLD（如 localhost）、空格、超长等
    public static function isUrl(string $url): bool
    {
        if ($url === '' || self::len($url) >= 2083 || str_starts_with($url, 'mailto:')) {
            return false;
        }
        if (preg_match('/[\s<>]/', $url) || str_contains($url, '\\')) {
            return false;
        }

        $protocols = ['http', 'https', 'ftp'];
        $rest = $url;
        // 协议（可选）
        if (preg_match('#^([a-z][a-z0-9+.-]*)://#i', $rest, $m)) {
            if (!in_array(strtolower($m[1]), $protocols, true)) {
                return false;
            }
            $rest = substr($rest, strlen($m[0]));
            if ($rest === '') {
                return false;
            }
        } elseif (preg_match('#^([a-z][a-z0-9+.-]*):/?/?#i', $rest)) {
            // 形如 "http:/x" 之类的畸形协议直接拒
            return false;
        }

        // 去掉 fragment 与 query、path
        $rest = preg_replace('/[?#].*$/', '', $rest);
        $rest = preg_replace('#/.*$#', '', $rest);
        if ($rest === '') {
            return false;
        }

        // auth@ 部分
        if (str_contains($rest, '@')) {
            $parts = explode('@', $rest);
            $rest = array_pop($parts);
            if ($rest === '') {
                return false;
            }
        }

        // 端口
        $hostname = $rest;
        if (preg_match('/:(\d+)$/', $hostname, $pm)) {
            $port = (int) $pm[1];
            if ($port <= 0 || $port > 65535) {
                return false;
            }
            $hostname = preg_replace('/:\d+$/', '', $hostname);
        }
        if ($hostname === '') {
            return false;
        }

        // IPv4 直接放行（validator.js 在 require_tld 下仍接受 IP 主机）
        if (filter_var($hostname, FILTER_VALIDATE_IP)) {
            return true;
        }

        // 每段长度 1-63，TLD 必须存在且为字母（require_tld:true）
        if (self::len($hostname) > 253) {
            return false;
        }
        $labels = explode('.', $hostname);
        if (count($labels) < 2) {
            return false;
        }
        foreach ($labels as $label) {
            if ($label === '' || self::len($label) > 63) {
                return false;
            }
            if (!preg_match('/^[a-z\x{00a1}-\x{ffff}0-9-]+$/iu', $label)) {
                return false;
            }
            if (str_starts_with($label, '-') || str_ends_with($label, '-')) {
                return false;
            }
        }
        $tld = end($labels);
        // require_tld:true -> TLD 至少 2 个字符且不含数字
        if (self::len($tld) < 2 || preg_match('/[0-9]/', $tld)) {
            return false;
        }
        return true;
    }
}
