<?php
namespace app\modules\monitor\frontend;

use app\common\ClickHouse;
use app\common\Logger;
use support\Db;
use support\Redis;

final class FrontendService
{
    public const PREFIX=\app\common\RedisKeys::FRONTEND_PREFIX;
    public const DIMENSIONS=['project','app','environment','release','route','action','metric','device','browser','page_size'];
    public const DIRTY="local t=redis.call('TIME'); local now=tonumber(t[1])*1000+math.floor(tonumber(t[2])/1000); local revision=math.max(now,tonumber(redis.call('GET',KEYS[2]) or '0')+1); redis.call('SET',KEYS[2],revision); for i=1,#ARGV do redis.call('ZADD',KEYS[1],revision,ARGV[i]) end; return revision";
    public const BUCKET="if(value=0,0,1+toUInt32(floor(log(1+value*if(metric='CLS',1000,1))/log(1.01))))";
    private static ?array $cached=null;
    private static float $cachedAt=0;
    public static function key(string $name):string{return self::PREFIX.$name;}
    public static function json(mixed $value):string{return json_encode($value,JSON_THROW_ON_ERROR|JSON_UNESCAPED_UNICODE|JSON_UNESCAPED_SLASHES);}
    public static function decimal(int|float $value):string {
        $raw=strtolower(self::json($value));
        if(!str_contains($raw,'e'))return str_contains($raw,'.')?rtrim(rtrim($raw,'0'),'.'):$raw;
        [$mantissa,$exponent]=explode('e',$raw);$dot=strpos($mantissa,'.');$position=($dot===false?strlen($mantissa):$dot)+(int)$exponent;$digits=str_replace('.','',$mantissa);
        $out=$position<=0?'0.'.str_repeat('0',-$position).$digits:($position>=strlen($digits)?$digits.str_repeat('0',$position-strlen($digits)):substr($digits,0,$position).'.'.substr($digits,$position));
        return str_contains($out,'.')?rtrim(rtrim($out,'0'),'.'):$out;
    }
    public static function signature(array $c):string {
        $a=$c['alerts'];$thresholds=(array)$a['thresholds'];ksort($thresholds,SORT_STRING);$pairs=[];foreach($thresholds as$m=>$v)$pairs[]=$m.'='.self::decimal($v);$projects=array_column(array_filter($c['projects'],fn($p)=>$p['enabled']),'id');sort($projects,SORT_STRING);
        return implode(';',[$a['enabled']?'true':'false',$a['windowMinutes'],$a['minSamples'],$a['consecutiveWindows'],implode(',',$pairs),implode(',',$projects)]);
    }
    public static function iso(float $ms):string{return gmdate('Y-m-d\TH:i:s',(int)floor($ms/1000)).sprintf('.%03dZ',((int)$ms)%1000);}
    public static function config(bool $force=false):array {
        if(!$force&&self::$cached&&microtime(true)-self::$cachedAt<10)return self::$cached;
        $row=Db::table('mon_frontend_config')->where('id',1)->first();self::$cached=$row?FrontendRules::config(json_decode($row->config)):FrontendRules::defaults();self::$cachedAt=microtime(true);return self::$cached;
    }
    public static function saveConfig(mixed $value):array {
        $config=FrontendRules::config($value);Db::table('mon_frontend_config')->updateOrInsert(['id'=>1],['config'=>self::json($config),'update_time'=>gmdate('Y-m-d H:i:s')]);self::$cached=$config;self::$cachedAt=microtime(true);return $config;
    }
    public static function ingest(mixed $input,string $origin,string $own):array {
        $batch=FrontendRules::batch($input);if(!FrontendRules::allowed(self::config(),$batch['project'],$origin,$own))throw new \app\common\ApiException('来源未开启前端采集',403);
        $rows=[];$hours=[];foreach($batch['events']as$e){$rows[]=['occurred_at'=>self::iso($e['occurredAt']),'updated_at'=>$e['updatedAt'],'id'=>$e['id'],'project'=>$batch['project'],'app'=>$batch['app'],'environment'=>$batch['environment'],'release'=>$batch['release'],'session_id'=>$batch['sessionId'],'metric'=>$e['metric'],'value'=>$e['value'],'sample_class'=>$e['sampleClass'],'sample_rate'=>$e['sampleRate'],'route'=>$e['route'],'action'=>$e['action'],'device'=>$e['device'],'browser'=>$e['browser'],'page_size'=>$e['pageSize'],'status'=>$e['status'],'request_id'=>$e['requestId'],'trace_id'=>$e['traceId'],'payload'=>self::json($e)];$hours[(string)(floor($e['occurredAt']/3600000)*3600)]=true;}
        ClickHouse::insert('mon_frontend_event',$rows,false);Redis::eval(self::DIRTY,2,self::key('dirty'),self::key('revision'),...array_keys($hours));return ['accepted'=>count($rows)];
    }
    private static function filters(array $q,array &$params):string {
        $clauses=[];foreach(['project','app','environment','route','action','metric','release','device','browser']as$f)if(($q[$f]??'')!==''){$params[$f]=$q[$f];$clauses[]="`$f`={".$f.':String}';}
        if(isset($q['pageSize'])){$params['pageSize']=$q['pageSize'];$clauses[]='page_size={pageSize:UInt16}';}return $clauses?implode(' AND ',$clauses):'1';
    }
    public static function events(array $q):array {
        if($q['hours']>720)FrontendRules::fail('明细仅保留30天');if(isset($q['sort'])&&!in_array($q['sort'],['occurredAt','value']))FrontendRules::fail('明细排序字段无效');
        $params=['start'=>self::iso(microtime(true)*1000-$q['hours']*3600000),'end'=>self::iso(microtime(true)*1000),'limit'=>$q['limit'],'offset'=>($q['page']-1)*$q['limit']];$where=self::filters($q,$params).' AND occurred_at>=parseDateTime64BestEffort({start:String}) AND occurred_at<=parseDateTime64BestEffort({end:String})';
        if(!empty($q['sampleClass'])){$where.=' AND sample_class={sampleClass:String}';$params['sampleClass']=$q['sampleClass'];}$sort=($q['sort']??'')==='value'?'value':'occurred_at';$order=strtoupper($q['order']);
        $rows=ClickHouse::query("SELECT payload,project,app,environment,release,session_id AS sessionId FROM mon_frontend_event FINAL WHERE $where ORDER BY $sort $order,occurred_at $order,id $order,project,app,environment LIMIT {limit:UInt32} OFFSET {offset:UInt32}",$params);$total=ClickHouse::query("SELECT count() AS total FROM mon_frontend_event FINAL WHERE $where",$params);
        return ['rows'=>array_map(function($r){$e=(array)json_decode($r['payload']);unset($r['payload']);return array_merge($e,$r);},$rows),'total'=>(int)($total[0]['total']??0)];
    }
    private static function quantile(float $f):string {$b="histogram.1[indexOf(arrayCumSum(histogram.2),arrayFirst(x -> x >= ceil(count*$f),arrayCumSum(histogram.2)))]";return "least(max,if($b=0,0,(pow(1.01,$b)-1)/if(metric='CLS',1000,1)))";}
    private static function aggregate(string $source,string $group):string{return "SELECT $group,sum(n) AS count,sum(failures) AS errorCount,max(maximum) AS max,sumMap(buckets,counts) AS histogram FROM ($source) GROUP BY $group";}
    private static function metrics(array $rows):array {return array_map(function($row){$row['count']=(int)$row['count'];if(isset($row['page_size'])){$row['pageSize']=(int)$row['page_size'];unset($row['page_size']);}if(($row['metric']??'')==='http'){$row['errorCount']=(int)($row['errorCount']??0);$row['errorRate']=$row['count']?$row['errorCount']/$row['count']:0;}else{$row['errorCount']=null;$row['errorRate']=null;}foreach(['p50','p75','p95','max','poorCount']as$f)if(isset($row[$f]))$row[$f]=0+$row[$f];return $row;},$rows);}
    public static function summary(array $q):array {
        $sort=$q['sort']??'p95';if(!in_array($sort,['p75','p95','count','max','poorCount','errorCount','errorRate','pageSize']))FrontendRules::fail('汇总排序无效');if($sort==='pageSize')$sort='page_size';$order=strtoupper($q['order']);$config=self::config();
        $p=['startHour'=>(int)floor((time()-$q['hours']*3600)/3600)*3600,'endHour'=>(int)floor(time()/3600)*3600,'limit'=>$q['limit'],'offset'=>($q['page']-1)*$q['limit']];$filter=self::filters($q,$p);$dims=implode(',',self::DIMENSIONS);$fields=implode(',',array_map(fn($f)=>"h.`$f` AS `$f`",self::DIMENSIONS));
        $src="SELECT h.hour AS hour,$fields,h.count AS n,h.error_count AS failures,h.maximum AS maximum,h.buckets AS buckets,h.counts AS counts FROM mon_frontend_hourly AS h FINAL INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL WHERE hour>=toDateTime({startHour:UInt32},'UTC') AND hour<=toDateTime({endHour:UInt32},'UTC')) AS c ON h.hour=c.hour AND h.revision=c.revision WHERE h.hour>=toDateTime({startHour:UInt32},'UTC') AND h.hour<=toDateTime({endHour:UInt32},'UTC') AND $filter";
        $grouped=self::aggregate($src,$dims);$pct=self::quantile(.5).' AS p50,'.self::quantile(.75).' AS p75,'.self::quantile(.95).' AS p95';$threshold='1e100';foreach((array)$config['alerts']['thresholds']as$m=>$v){$p['threshold_'.$m]=$v;$threshold="if(metric='$m',{threshold_$m:Float64},$threshold)";}
        $poor="arraySum(arrayMap((b,n)->if(least(max,if(b=0,0,(pow(1.01,b)-1)/if(metric='CLS',1000,1)))>$threshold,n,0),histogram.1,histogram.2)) AS poorCount";
        $rows=ClickHouse::query("SELECT $dims,count,errorCount,if(metric='http',errorCount/count,NULL) AS errorRate,max,$pct,$poor FROM ($grouped) ORDER BY $sort $order,$dims LIMIT {limit:UInt32} OFFSET {offset:UInt32}",$p);$total=ClickHouse::query("SELECT count() AS total FROM ($grouped)",$p);
        $trend=ClickHouse::query("SELECT formatDateTime(hour,'%Y-%m-%dT%H:%i:%SZ','UTC') AS hourLabel,project,app,environment,page_size,metric,count,errorCount,$pct FROM (".self::aggregate($src,'hour,project,app,environment,page_size,metric').') ORDER BY hour,project,app,environment,metric LIMIT 60001',$p);
        $releases=ClickHouse::query("SELECT project,app,environment,page_size,release,metric,count,errorCount,$pct FROM (".self::aggregate($src,'project,app,environment,page_size,release,metric').') ORDER BY count DESC,project,app,environment,release,metric LIMIT 201',$p);
        foreach($trend as&$point){$point['hour']=$point['hourLabel'];unset($point['hourLabel']);}unset($point);
        $errors=[];foreach(Redis::hgetall(self::key('rollup_errors'))as$hour=>$error)$errors[]=['hour'=>gmdate('Y-m-d\TH:i:s\Z',(int)$hour),'error'=>$error];
        return ['rows'=>self::metrics($rows),'total'=>(int)($total[0]['total']??0),'trend'=>self::metrics(array_slice($trend,0,60000)),'releases'=>self::metrics(array_slice($releases,0,200)),'alerts'=>array_values(array_filter(self::alerts($config,$q),fn($a)=>$a['state']==='breach')),'capabilities'=>['rawRetentionDays'=>30,'hourlyRetentionDays'=>180,'rawMaxHours'=>720,'histogramRelativeError'=>.01,'histogramResolutionMs'=>.01,'clsResolution'=>.00001,'source'=>'hourly_baseline','aggregationIntervalSeconds'=>10,'aggregationLagSeconds'=>null,'pendingHours'=>(int)Redis::zcard(self::key('dirty')),'rollupErrors'=>$errors,'trendTruncated'=>count($trend)>60000,'releaseTruncated'=>count($releases)>200,'timeRange'=>'utc_hour_buckets']];
    }
    public static function maintain():void {
        $token=bin2hex(random_bytes(16));if(!Redis::set(self::key('lease'),$token,'EX',60,'NX'))return;
        try {try{self::rebuild();}catch(\Throwable $e){Logger::error('frontend',$e->__toString());}if(Redis::get(self::key('lease'))===$token)self::publishAlerts($token);if(Redis::get(self::key('lease'))===$token)self::cleanup();}
        finally{Redis::eval("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('DEL',KEYS[1]) end return 0",1,self::key('lease'),$token);}
    }
    public static function rebuild():void {
        $pending=Redis::zrange(self::key('dirty'),0,1023,['withscores'=>true]);$hour=null;$revision=0;
        foreach($pending as$h=>$r){if((float)(Redis::zscore(self::key('retry'),(string)$h)?:0)<=time()){$hour=(int)$h;$revision=(int)$r;break;}}if($hour===null)return;
        if($hour<time()-30*86400){Redis::hset(self::key('rollup_errors'),(string)$hour,'明细已过期无法重建');Redis::zrem(self::key('dirty'),(string)$hour);Redis::zrem(self::key('retry'),(string)$hour);return;}
        try{
            $dims=implode(',',self::DIMENSIONS);$bucket=self::BUCKET;$rows=ClickHouse::query("SELECT $dims,$bucket AS bucket,count() AS n,countIf(metric='http' AND (status=0 OR status>=400 OR JSONExtractString(payload,'attribution','phase')='error')) AS failures,max(value) AS maximum FROM mon_frontend_event FINAL WHERE occurred_at>=toDateTime({hour:UInt32},'UTC') AND occurred_at<toDateTime({end:UInt32},'UTC') AND sample_class='baseline' GROUP BY $dims,bucket LIMIT 100001",['hour'=>$hour,'end'=>$hour+3600]);if(count($rows)>100000)throw new \RuntimeException('小时分桶超限');$groups=[];
            foreach($rows as$r){$key=implode("\0",array_map(fn($f)=>$r[$f],self::DIMENSIONS));if(!isset($groups[$key])){if(count($groups)>=10000)throw new \RuntimeException('小时分组超限');$groups[$key]=array_intersect_key($r,array_flip(self::DIMENSIONS))+['hour'=>gmdate('Y-m-d H:i:s',$hour),'revision'=>$revision,'count'=>0,'error_count'=>0,'maximum'=>0,'buckets'=>[],'counts'=>[]];}$g=&$groups[$key];$g['count']+=(int)$r['n'];$g['error_count']+=(int)$r['failures'];$g['maximum']=max($g['maximum'],(float)$r['maximum']);$g['buckets'][]=(int)$r['bucket'];$g['counts'][]=(int)$r['n'];unset($g);}
            foreach($groups as&$g)array_multisort($g['buckets'],SORT_ASC,SORT_NUMERIC,$g['counts']);unset($g);$snap=array_values($groups);if(strlen(self::json($snap))>16*1024*1024)throw new \RuntimeException('小时快照超限');
            ClickHouse::insert('mon_frontend_hourly',$snap,false);ClickHouse::insert('mon_frontend_hour_commit',[['hour'=>gmdate('Y-m-d H:i:s',$hour),'revision'=>$revision]],false);
            Redis::eval("local current=redis.call('ZSCORE',KEYS[1],ARGV[1]); if current and tonumber(current)<=tonumber(ARGV[2]) then return redis.call('ZREM',KEYS[1],ARGV[1]) end return 0",1,self::key('dirty'),(string)$hour,(string)$revision);Redis::zrem(self::key('retry'),(string)$hour);Redis::hdel(self::key('rollup_errors'),(string)$hour);
        }catch(\Throwable $e){Redis::zadd(self::key('retry'),time()+60,(string)$hour);Redis::hset(self::key('rollup_errors'),(string)$hour,substr($e->getMessage(),0,256));Redis::expire(self::key('rollup_errors'),31*86400);throw $e;}
        foreach(Redis::hkeys(self::key('rollup_errors'))as$h)if((int)$h<time()-31*86400)Redis::hdel(self::key('rollup_errors'),$h);
    }
    public static function histogram(array $hist,float $max,string $metric):float {usort($hist,fn($a,$b)=>$a[0]<=>$b[0]);$target=ceil(array_sum(array_column($hist,1))*.75);$n=0;foreach($hist as[$bucket,$count]){$n+=$count;if($n>=$target)return min($max,$bucket===0?0:(pow(1.01,$bucket)-1)/($metric==='CLS'?1000:1));}return 0;}
    public static function alerts(array $config,?array $q=null):array {
        if(!$config['enabled']||!$config['alerts']['enabled'])return [];$a=$config['alerts'];$width=$a['windowMinutes']*60;$end=(int)floor(time()/$width)*$width;$p=['start'=>$end-$width*$a['consecutiveWindows'],'end'=>$end,'window'=>$width];$where=$q?self::filters($q,$p):"environment='production'";$bucket=self::BUCKET;
        $rows=ClickHouse::query("SELECT project,app,environment,route,action,metric,page_size AS pageSize,intDiv(toUnixTimestamp(occurred_at),{window:UInt32})*{window:UInt32} AS window,$bucket AS bucket,count() AS n,max(value) AS maximum FROM mon_frontend_event FINAL WHERE sample_class='baseline' AND occurred_at>=toDateTime({start:UInt32},'UTC') AND occurred_at<toDateTime({end:UInt32},'UTC') AND $where GROUP BY project,app,environment,route,action,metric,page_size,window,bucket LIMIT 100001",$p);if(count($rows)>100000)throw new \RuntimeException('告警维度超限');$groups=[];$thresholds=(array)$a['thresholds'];$projects=array_column(array_filter($config['projects'],fn($p)=>$p['enabled']),'id');
        foreach($rows as$r){if(!isset($thresholds[$r['metric']])||!in_array($r['project'],$projects,true))continue;$key=self::identity($r);if(!isset($groups[$key]))$groups[$key]=['row'=>array_intersect_key($r,array_flip(['project','app','environment','route','action','metric','pageSize'])),'windows'=>[]];$window=$r['window'];$w=$groups[$key]['windows'][$window]??['hist'=>[],'max'=>0,'count'=>0];$w['hist'][]=[(int)$r['bucket'],(int)$r['n']];$w['max']=max($w['max'],(float)$r['maximum']);$w['count']+=(int)$r['n'];$groups[$key]['windows'][$window]=$w;}
        $out=[];foreach($groups as$g){$windows=$g['windows'];if(count($windows)!==$a['consecutiveWindows']||count(array_filter($windows,fn($w)=>$w['count']<$a['minSamples'])))continue;$row=$g['row'];$values=array_map(fn($w)=>self::histogram($w['hist'],$w['max'],$row['metric']),$windows);$threshold=$thresholds[$row['metric']];$bad=count(array_filter($values,fn($v)=>$v>$threshold));if($bad!==0&&$bad!==count($values))continue;$out[]=$row+['pageSize'=>(int)$row['pageSize'],'threshold'=>$threshold,'count'=>array_sum(array_column($windows,'count')),'p75'=>max($values),'state'=>$bad?'breach':'healthy','windowEnd'=>gmdate('Y-m-d\TH:i:s\Z',$end),'windows'=>$a['consecutiveWindows']];}usort($out,fn($x,$y)=>strcmp(self::identity($x),self::identity($y)));return $out;
    }
    private static function identity(array $r):string{return implode("\0",array_map(fn($f)=>$r[$f],['project','app','environment','route','action','metric','pageSize']));}
    private static function publishAlerts(string $token):void {
        $c=self::config();if(!$c['enabled']||!$c['alerts']['enabled'])return;$a=$c['alerts'];
        $signature=self::signature($c);$stateRound=hash('sha256',$signature).':'.floor(time()/($a['windowMinutes']*60));$round=$stateRound.':'.(Redis::get(self::key('revision'))?:'0');if(Redis::get(self::key('alert_round'))===$round)return;
        $states=Redis::hgetall(self::key('alert_states'));if(count($states)>=10000){asort($states);foreach(array_slice(array_keys($states),0,max(1000,count($states)-9000))as$id){Redis::hdel(self::key('alert_states'),$id);unset($states[$id]);}}
        foreach(self::alerts($c)as$row){if(!Redis::eval("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('EXPIRE',KEYS[1],60) end return 0",1,self::key('lease'),$token))return;$key=substr(hash('sha256',self::identity($row)),0,32);$prefix=$stateRound.':'.$row['state'].':';if(str_starts_with($states[$key]??'',$prefix))continue;if(!isset($states[$key])&&count($states)>=10000){$ordered=array_keys($states);usort($ordered,fn($x,$y)=>(int)substr($states[$x],strrpos($states[$x],':')+1)<=>(int)substr($states[$y],strrpos($states[$y],':')+1));foreach(array_slice($ordered,0,1000)as$old){Redis::hdel(self::key('alert_states'),$old);unset($states[$old]);}}
            if($row['state']==='breach'||Db::table('mon_frontend_alert')->where('id',$key)->exists())Db::table('mon_frontend_alert')->updateOrInsert(['id'=>$key],['state'=>$row['state'],'payload'=>self::json($row),'updated_at'=>gmdate('Y-m-d H:i:s')]);Redis::hset(self::key('alert_states'),$key,$prefix.time());Redis::expire(self::key('alert_states'),31*86400);$states[$key]=$prefix.time();}
        Redis::eval("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('SET',KEYS[2],ARGV[2],'EX',86400) end return 0",2,self::key('lease'),self::key('alert_round'),$token,$round);
        Db::table('mon_frontend_alert')->where('state','healthy')->where('updated_at','<',gmdate('Y-m-d H:i:s',time()-30*86400))->orderBy('updated_at')->limit(1000)->delete();
    }
    public static function history(array $q):array {$b=Db::table('mon_frontend_alert');foreach(['project','app','environment']as$f)if(!empty($q[$f]))$b->whereRaw("JSON_UNQUOTE(JSON_EXTRACT(`payload`,'$.$f'))=?",[$q[$f]]);if(!empty($q['state']))$b->where('state',$q['state']);$total=(clone $b)->count();$rows=$b->orderByDesc('updated_at')->orderBy('id')->offset(($q['page']-1)*$q['limit'])->limit($q['limit'])->get();return ['rows'=>array_map(fn($r)=>array_merge(json_decode($r->payload,true),['id'=>$r->id,'updatedAt'=>gmdate('Y-m-d\TH:i:s.000\Z',strtotime($r->updated_at.' UTC'))]),$rows->all()),'total'=>$total];}
    private static function cleanup():void {$round=(string)floor(time()/3600);if(Redis::get(self::key('cleanup_round'))===$round)return;Redis::setex(self::key('cleanup_round'),172800,$round);$rows=ClickHouse::query('SELECT toUnixTimestamp(h.hour) AS bucketHour,c.revision AS committedRevision FROM mon_frontend_hourly AS h INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL) AS c ON h.hour=c.hour WHERE h.revision<c.revision AND h.hour<toStartOfHour(now()) AND h.hour>=now()-INTERVAL 30 DAY GROUP BY h.hour,c.revision ORDER BY h.hour DESC LIMIT 24');$clauses=[];foreach($rows as$r){$hour=(int)$r['bucketHour'];$revision=(int)$r['committedRevision'];$clauses[]="(hour=toDateTime($hour,'UTC') AND revision<$revision)";}if($clauses)ClickHouse::command('DELETE FROM mon_frontend_hourly WHERE '.implode(' OR ',$clauses).' SETTINGS lightweight_deletes_sync=0');}
}
