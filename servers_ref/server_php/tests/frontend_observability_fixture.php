<?php
// Isolated HTTP/storage harness: substitutes only session identity, calls production middleware/controller/service.
if(!str_starts_with(getenv('DB_DATABASE')?:'','frontend_fixture_'))throw new RuntimeException('Refusing non-fixture database');
require dirname(__DIR__).'/vendor/autoload.php';
Webman\Config::load(dirname(__DIR__).'/config',['route','process','bootstrap']);
date_default_timezone_set('UTC');
use app\modules\monitor\frontend\FrontendService as S;
use app\modules\monitor\frontend\FrontendController as C;
use app\modules\monitor\frontend\FrontendMiddleware as M;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
putenv('API_GLOBAL_PREFIX=/');
$handler=function(Request $r):Webman\Http\Response {
$path=$r->path();$verb=$r->method();$map=['GET /monitor/frontend/config'=>'config','PUT /monitor/frontend/config'=>'save','GET /monitor/frontend/events'=>'events','POST /monitor/frontend/events'=>'ingest','OPTIONS /monitor/frontend/events'=>'preflight','GET /monitor/frontend/summary'=>'summary','GET /monitor/frontend/alerts'=>'alerts'];
$action=$map[$verb.' '.$path]??null;$token=str_replace('Bearer ','',$r->header('authorization',''));$identities=['fixture-admin'=>[42,0,['*:*:*']],'fixture-read'=>[43,0,['monitor:frontend:list']],'fixture-none'=>[44,0,[]],'fixture-tenant'=>[45,9,['*:*:*']]];
try{
    if($path==='/fixture/maintain') {if($token!=='fixture-admin')throw new ApiException('unauthorized',403);S::maintain();$response=Result::data(['maintained'=>true]);}
    else {
        if(!$action)throw new ApiException('Not found',404);$r->controller=C::class;$r->action=$action;
        if(!in_array($action,['ingest','preflight'],true)){if(!isset($identities[$token]))throw new ApiException('unauthorized',401);[$r->userId,$r->tenantId]=$identities[$token];}
        $dispatch=fn($request)=>(new app\middleware\PermissionMiddleware())->process($request,fn($request)=>(new C())->$action($request));
        // Use /monitor prefix for this fixture, matching production prefix composition.
        putenv('API_GLOBAL_PREFIX=/');$response=(new M())->process($r,$dispatch);
    }
}catch(ApiException $e){$response=new support\Response($e->getHttpStatus(),['Content-Type'=>'application/json'],S::json(['code'=>$e->getErrCode(),'msg'=>$e->getMessage()]));}
catch(Throwable $e){error_log($e->__toString());$response=new support\Response(500,['Content-Type'=>'application/json'],S::json(['code'=>500,'msg'=>$e->getMessage()]));}
return $response;
};
if(PHP_SAPI==='cli-server') {
    $body=file_get_contents('php://input');$raw=$_SERVER['REQUEST_METHOD'].' '.$_SERVER['REQUEST_URI']." HTTP/1.1\r\n";
    foreach(getallheaders()as$k=>$v){if(strtolower($k)==='transfer-encoding')continue;$raw.=$k.': '.$v."\r\n";}$raw.="\r\n".$body;
    $response=$handler(new Request($raw));http_response_code($response->getStatusCode());foreach($response->getHeaders()as$k=>$v)header($k.': '.$v);echo $response->rawBody();
} else {
    Workerman\Worker::$logFile='php://stderr';
    Workerman\Protocols\Http::requestClass(Request::class);
    $worker=new Workerman\Worker('tcp://127.0.0.1:'.getenv('FRONTEND_FIXTURE_PORT'));
    $worker->protocol=app\modules\monitor\frontend\FrontendHttp::class;
    $process=new app\process\FrontendMonitor();
    $worker->onWorkerStart=[$process,'onWorkerStart'];$worker->onWorkerStop=[$process,'onWorkerStop'];
    $worker->onMessage=function($connection,Request $r)use($handler){$connection->send($handler($r));};
    Workerman\Worker::runAll();
}
