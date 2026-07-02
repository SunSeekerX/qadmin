<?php

namespace app\common;

use support\Response;

// 统一响应封装，对齐 NestJS AjaxResult（code/msg 在顶层，data 按场景摊平或嵌套）
class Result
{
    // 构造 JSON 响应，UTF-8 + 不转义中文
    private static function json(array $body): Response
    {
        return new Response(200, ['Content-Type' => 'application/json; charset=utf-8'], json_encode($body, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES));
    }

    // 成功，只有 code/msg
    public static function ok(string $msg = 'Ok'): Response
    {
        return self::json(['code' => 200, 'msg' => $msg]);
    }

    // 成功，data 嵌套：{code,msg,data}
    public static function data($data, string $msg = 'Ok'): Response
    {
        return self::json(['code' => 200, 'msg' => $msg, 'data' => $data]);
    }

    // 分页：data 包裹 {rows,total}，对齐 NestJS AjaxResult（{code,msg,data:{rows,total}}）
    public static function page(array $rows, int $total, string $msg = 'Ok'): Response
    {
        return self::json(['code' => 200, 'msg' => $msg, 'data' => ['rows' => $rows, 'total' => $total]]);
    }

    // 列表：data 包裹 {list,total}
    public static function list(array $list, int $total, string $msg = 'Ok'): Response
    {
        return self::json(['code' => 200, 'msg' => $msg, 'data' => ['list' => $list, 'total' => $total]]);
    }

    // 自定义字段：data 包裹 {...$extra}（getInfo/getRouters/login 等用），对齐 NestJS 一律 data 嵌套
    public static function raw(array $extra, string $msg = 'Ok'): Response
    {
        return self::json(['code' => 200, 'msg' => $msg, 'data' => $extra]);
    }

    // 失败
    public static function error(string $msg = 'Fail', int $code = 500): Response
    {
        return self::json(['code' => $code, 'msg' => $msg]);
    }
}
