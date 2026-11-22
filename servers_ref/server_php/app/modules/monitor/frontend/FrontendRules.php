<?php
namespace app\modules\monitor\frontend;

use app\common\ApiException;

final class FrontendRules
{
    public const METRICS = ['LCP','INP','CLS','FCP','TTFB','route_ready','action','http','longtask','loaf','dom_nodes','vue_components'];
    public static function fail(string $message): never { throw new ApiException($message, 400); }
    public static function object(mixed $value): array { if (!$value instanceof \stdClass) self::fail('对象格式无效'); return get_object_vars($value); }
    public static function text(mixed $value, int $max, bool $empty=false): string {
        if (!is_string($value) || (!$empty && $value==='') || strlen($value)>$max || preg_match('/[\x00-\x1f\x7f]/', $value)) self::fail('文本无效'); return $value;
    }
    public static function id(mixed $value, int $max, bool $empty=false): string {
        $value=self::text($value,$max,$empty); if ($value!=='' && !preg_match('/^[A-Za-z0-9][A-Za-z0-9_.:-]*$/D',$value)) self::fail('标识无效'); return $value;
    }
    public static function number(mixed $value, float $min, float $max, bool $integer=false): int|float {
        if ((!is_int($value)&&!is_float($value)) || !is_finite((float)$value) || $value<$min || $value>$max || ($integer&&floor($value)!=$value)) self::fail('数值无效'); return $integer?(int)$value:$value;
    }
    public static function boolean(mixed $value): bool { if (!is_bool($value)) self::fail('开关无效'); return $value; }
    public static function origin(string $value): string {
        $u=parse_url($value); if (!$u || !in_array($u['scheme']??'', ['http','https'],true) || empty($u['host']) || isset($u['user']) || isset($u['pass']) || isset($u['query']) || isset($u['fragment']) || !in_array($u['path']??'', ['', '/'],true)) self::fail('来源必须为HTTP(S) Origin');
        $port=$u['port']??null; return strtolower($u['scheme'].'://'.$u['host']).(($port && !(($u['scheme']==='http'&&$port===80)||($u['scheme']==='https'&&$port===443)))?':'.$port:'');
    }
    public static function defaults(): array { return ['enabled'=>true,'projects'=>[['id'=>'qadmin','name'=>'qadmin','enabled'=>true,'origins'=>[]]],'alerts'=>['enabled'=>true,'minSamples'=>20,'windowMinutes'=>15,'consecutiveWindows'=>2,'thresholds'=>(object)['INP'=>200,'LCP'=>2500,'CLS'=>.1,'route_ready'=>2000,'action'=>1000,'http'=>2000]]]; }
    public static function config(mixed $input): array {
        $v=self::object($input); $a=self::object($v['alerts']??null); $projects=$v['projects']??null;
        if (!is_array($projects)||count($projects)<1||count($projects)>32) self::fail('项目数量须为1-32');
        $ids=[]; $out=[];
        foreach($projects as $raw) { $p=self::object($raw); $id=self::id($p['id']??null,64); if(isset($ids[$id]))self::fail('项目重复'); $ids[$id]=true; $origins=$p['origins']??null; if(!is_array($origins)||count($origins)>20)self::fail('来源数量无效'); $out[]=['id'=>$id,'name'=>self::text($p['name']??null,128),'enabled'=>self::boolean($p['enabled']??null),'origins'=>array_values(array_unique(array_map(fn($o)=>self::origin(self::text($o,256)),$origins)))]; }
        $thresholds=self::object($a['thresholds']??null); foreach($thresholds as $metric=>$value) { if(!in_array($metric,self::METRICS,true))self::fail('指标无效'); self::number($value,.000001,86400000); }
        return ['enabled'=>self::boolean($v['enabled']??null),'projects'=>$out,'alerts'=>['enabled'=>self::boolean($a['enabled']??null),'minSamples'=>self::number($a['minSamples']??null,2,100000,true),'windowMinutes'=>self::number($a['windowMinutes']??null,5,60,true),'consecutiveWindows'=>self::number($a['consecutiveWindows']??null,2,4,true),'thresholds'=>(object)$thresholds]];
    }
    public static function allowed(array $config,string $project,string $origin,string $own): bool {
        if(!$config['enabled'])return false; try{$origin=self::origin($origin);$own=self::origin($own);}catch(\Throwable){return false;}
        foreach($config['projects'] as $p)if($p['id']===$project&&$p['enabled'])return $p['origins']?in_array($origin,$p['origins'],true):$origin===$own; return false;
    }
    private static function metadata(mixed $input,bool $numeric): object {
        $values=$input===null?[]:self::object($input); if(count($values)>($numeric?12:16))self::fail('附加字段过多');
        foreach($values as $key=>$value){ self::id($key,64); if($numeric)self::number($value,0,86400000); elseif(is_bool($value))continue; elseif(is_int($value)||is_float($value))self::number($value,-86400000,86400000); else self::text($value,256,true); }
        if(strlen(json_encode($values,JSON_UNESCAPED_UNICODE|JSON_UNESCAPED_SLASHES))>4096)self::fail('附加字段过长');return (object)$values;
    }
    public static function batch(mixed $input): array {
        $v=self::object($input); $events=$v['events']??null; if(!is_array($events)||!count($events)||count($events)>50)self::fail('事件数量须为1-50');
        $out=['project'=>self::id($v['project']??null,64),'app'=>self::id($v['app']??null,32),'environment'=>self::id($v['environment']??null,32),'release'=>self::text($v['release']??null,128,true),'sessionId'=>self::id($v['sessionId']??null,128),'events'=>[]];
        $ids=[];$now=(int)floor(microtime(true)*1000);
        foreach($events as $raw){ $e=self::object($raw);$id=self::id($e['id']??null,128);if(isset($ids[$id]))self::fail('同批事件ID重复');$ids[$id]=true;
            $time=self::number($e['occurredAt']??null,$now-29*86400000,$now+60000,true);$updated=self::number($e['updatedAt']??null,$time,$now+60000,true);
            if(!in_array($e['metric']??null,self::METRICS,true)||!in_array($e['sampleClass']??null,['baseline','diagnostic'],true)||!in_array($e['device']??null,['desktop','mobile','tablet','unknown'],true))self::fail('指标或维度无效');
            $route=self::text($e['route']??null,256);if(!str_starts_with($route,'/')||strpbrk($route,'?#')!==false)self::fail('路由必须为模板');
            $caps=$e['capabilities']??[];if(!is_array($caps)||count($caps)>20)self::fail('能力字段无效');foreach($caps as $c)self::text($c,64);
            $out['events'][]=['id'=>$id,'occurredAt'=>$time,'updatedAt'=>$updated,'metric'=>$e['metric'],'value'=>self::number($e['value']??null,0,86400000),'sampleClass'=>$e['sampleClass'],'sampleRate'=>self::number($e['sampleRate']??null,PHP_FLOAT_MIN,1),'route'=>$route,'action'=>self::id($e['action']??'',128,true),'device'=>$e['device'],'browser'=>self::id($e['browser']??null,32),'pageSize'=>self::number($e['pageSize']??0,0,1000,true),'status'=>self::number($e['status']??0,0,65535,true),'requestId'=>self::id($e['requestId']??'',128,true),'traceId'=>self::id($e['traceId']??'',128,true),'durationParts'=>self::metadata($e['durationParts']??null,true),'attribution'=>self::metadata($e['attribution']??null,false),'capabilities'=>$caps];
        }return $out;
    }
    public static function query(array $input): array {
        $q=['project'=>'qadmin','environment'=>'production','hours'=>24,'page'=>1,'limit'=>50,'order'=>'desc'];
        foreach(['project'=>64,'app'=>32,'environment'=>32,'action'=>128,'browser'=>32]as$key=>$max)if(isset($input[$key]))$q[$key]=self::id($input[$key],$max,!in_array($key,['project','environment']));
        foreach(['route'=>256,'release'=>128]as$key=>$max)if(isset($input[$key]))$q[$key]=self::text($input[$key],$max,true);
        foreach(['hours'=>[1,4320],'page'=>[1,10000],'limit'=>[1,1000],'pageSize'=>[0,1000]]as$key=>$range)if(isset($input[$key])){if(!is_scalar($input[$key])||!preg_match('/^\d+$/D',(string)$input[$key]))self::fail('分页无效');$q[$key]=self::number((int)$input[$key],$range[0],$range[1],true);}
        foreach(['metric'=>array_merge([''],self::METRICS),'device'=>['','desktop','mobile','tablet','unknown'],'sampleClass'=>['','baseline','diagnostic'],'sort'=>['occurredAt','value','p75','p95','count','max','poorCount','errorCount','errorRate','pageSize'],'order'=>['asc','desc'],'state'=>['','breach','healthy']]as$key=>$choices)if(isset($input[$key])){if(!in_array($input[$key],$choices,true))self::fail('筛选无效');$q[$key]=$input[$key];}return $q;
    }
}
