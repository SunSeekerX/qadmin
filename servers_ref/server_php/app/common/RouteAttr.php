<?php

namespace app\common;

use Webman\Http\Request;

// 读取当前请求目标控制器方法上的 PHP8 Attribute（对齐 NestJS 反射读装饰器元数据）
// 常驻进程下按 controller::action 缓存实例（attribute 是不可变元数据）
class RouteAttr
{
    private static array $cache = [];

    public static function get(Request $request, string $attrClass): ?object
    {
        $controller = $request->controller;
        $action = $request->action;
        if (!$controller || !$action) {
            return null;
        }
        $ck = "$controller::$action";
        if (!isset(self::$cache[$ck])) {
            self::$cache[$ck] = self::reflect($controller, $action);
        }
        return self::$cache[$ck][$attrClass] ?? null;
    }

    public static function has(Request $request, string $attrClass): bool
    {
        return self::get($request, $attrClass) !== null;
    }

    private static function reflect(string $controller, string $action): array
    {
        $out = [];
        try {
            $m = new \ReflectionMethod($controller, $action);
        } catch (\Throwable) {
            return $out;
        }
        foreach ($m->getAttributes() as $attr) {
            try {
                $out[$attr->getName()] = $attr->newInstance();
            } catch (\Throwable) {
                // 忽略无法实例化的 attribute
            }
        }
        return $out;
    }
}
