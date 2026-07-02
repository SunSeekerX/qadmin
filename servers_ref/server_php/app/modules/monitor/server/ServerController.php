<?php

namespace app\modules\monitor\server;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\RequiresPermissions;

// 服务器信息控制器（薄壳）。对齐 NestJS MonServerController
// GET /monitor/server 返回 {cpu,mem,sys,sysFiles,node}，权限 monitor:server:query
class ServerController
{
    // GET /monitor/server：服务器信息聚合
    #[RequiresPermissions('monitor:server:query')]
    public function data(Request $request): Response
    {
        return Result::data(ServerService::getServerInfo());
    }
}
