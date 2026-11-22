<?php
namespace app\modules\monitor\frontend;

use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\attributes\PublicRoute;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\TenantIgnore;
use support\Response;

#[TenantIgnore]
final class FrontendController
{
    private static function platform(Request $r):void {if($r->userId===null||$r->tenantId!==0)throw new ApiException('仅平台管理员可操作',403);}
    #[PublicRoute]
    public function ingest(Request $r):Response {return Result::data(FrontendService::ingest(json_decode($r->rawBody()),(string)$r->header('origin',''),FrontendMiddleware::ownOrigin($r)));}
    #[PublicRoute]
    public function preflight(Request $r):Response{return new Response(204);}
    #[RequiresPermissions('monitor:frontend:list')]
    public function config(Request $r):Response {self::platform($r);return Result::data(FrontendService::config(true));}
    #[RequiresPermissions('monitor:frontend:edit')]
    public function save(Request $r):Response {self::platform($r);return Result::data(FrontendService::saveConfig(json_decode($r->rawBody())));}
    #[RequiresPermissions('monitor:frontend:list')]
    public function summary(Request $r):Response {self::platform($r);return Result::data(FrontendService::summary(FrontendRules::query($r->get())));}
    #[RequiresPermissions('monitor:frontend:list')]
    public function events(Request $r):Response {self::platform($r);return Result::data(FrontendService::events(FrontendRules::query($r->get())));}
    #[RequiresPermissions('monitor:frontend:list')]
    public function alerts(Request $r):Response {self::platform($r);return Result::data(FrontendService::history(FrontendRules::query($r->get())));}
}
