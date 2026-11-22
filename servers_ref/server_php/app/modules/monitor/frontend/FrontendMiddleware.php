<?php
namespace app\modules\monitor\frontend;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use support\Redis;
use app\common\Logger;

final class FrontendMiddleware implements MiddlewareInterface
{
    public static function ownOrigin(Request $r):string {
        $scheme='http';$remote=$r->connection?->getRemoteIp();
        if(in_array($remote,['127.0.0.1','::1'],true)&&in_array($r->header('x-forwarded-proto'),['http','https'],true))$scheme=$r->header('x-forwarded-proto');
        return $scheme.'://'.$r->host();
    }
    public function process(Request $r,callable $handler):Response {
        $prefix=rtrim(getenv('API_GLOBAL_PREFIX')?:'/api-php','/');if($r->path()!==$prefix.'/monitor/frontend/events'||!in_array($r->method(),['POST','OPTIONS'],true))return $handler($r);
        try{$config=FrontendService::config();$origin=(string)$r->header('origin','');$allowed=false;foreach($config['projects']as$p)if(FrontendRules::allowed($config,$p['id'],$origin,self::ownOrigin($r)))$allowed=true;
            if(!$allowed)return new Response(403,['Content-Type'=>'application/json'],FrontendService::json(['code'=>403,'msg'=>'来源未开启前端采集']));
            $headers=['Access-Control-Allow-Origin'=>$origin,'Access-Control-Allow-Methods'=>'POST, OPTIONS','Access-Control-Allow-Headers'=>'Content-Type','Access-Control-Max-Age'=>'600','Vary'=>'Origin'];
            if($r->method()==='OPTIONS')return new Response(204,$headers);
            if(strtolower(trim(explode(';',$r->header('content-type',''))[0]))!=='application/json')return new Response(415,$headers+['Content-Type'=>'application/json'],FrontendService::json(['code'=>415,'msg'=>'仅支持JSON']));
            if((int)$r->header('content-length',0)>65536||strlen($r->rawBody())>65536)return new Response(413,$headers+['Content-Type'=>'application/json'],FrontendService::json(['code'=>413,'msg'=>'上报超过64KiB']));
            $ip=$r->connection?->getRemoteIp()??'unknown';$key=FrontendService::key('ingest:').hash('sha256',$ip).':'.floor(time()/60);$n=Redis::eval("local n=redis.call('INCR',KEYS[1]);if n==1 then redis.call('EXPIRE',KEYS[1],60)end;return n",1,$key);if($n>120)return new Response(429,$headers+['Retry-After'=>'60','Content-Type'=>'application/json'],FrontendService::json(['code'=>429,'msg'=>'请求过于频繁']));
            return $handler($r)->withHeaders($headers);
        }catch(\app\common\ApiException $e){return new Response($e->getHttpStatus(),($headers??[])+['Content-Type'=>'application/json'],FrontendService::json(['code'=>$e->getErrCode(),'msg'=>$e->getMessage()]));}
        catch(\Throwable $e){Logger::error('frontend',$e->__toString());return new Response(503,['Content-Type'=>'application/json'],FrontendService::json(['code'=>503,'msg'=>'性能监控暂不可用']));}
    }
}
