<?php

namespace app\modules\monitor\online;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 在线用户控制器（薄壳）。属性镜像 NestJS 装饰器；权限/操作日志由中间件反射处理
class OnlineController
{
    // 查询在线用户：纯 Redis SCAN，rows/total 摊平到顶层（对齐 NestJS Object.assign）
    #[RequiresPermissions('monitor:online:query')]
    public function list(Request $request): Response
    {
        $result = OnlineService::online(
            (string) $request->get('ipaddr', ''),
            (string) $request->get('userName', ''),
        );
        return Result::page($result['rows'], $result['total']);
    }

    // 强退：删除指定在线 session 并吊销其 JWT。tokenKey 为完整在线 key（含冒号）
    #[RequiresPermissions('monitor:online:forceLogout')]
    #[OperLog(title: '强退用户', businessType: BusinessType::FORCE)]
    public function delete(Request $request, $tokenKey): Response
    {
        OnlineService::deletOnline((string) $tokenKey);
        return Result::ok();
    }
}
