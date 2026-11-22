<?php
require dirname(__DIR__).'/vendor/autoload.php';
use app\modules\monitor\frontend\FrontendRules as R;
use app\modules\monitor\frontend\FrontendService as S;
use app\modules\monitor\frontend\FrontendController;
use app\common\attributes\PublicRoute;
use app\common\attributes\RequiresPermissions;
function check($value,$label){if(!$value)throw new RuntimeException($label);}
function rejects(callable $fn){try{$fn();}catch(app\common\ApiException){return;}throw new RuntimeException('Expected rejection');}
$now=(int)floor(microtime(true)*1000);
$batch=(object)['project'=>'qadmin','app'=>'admin','environment'=>'production','release'=>'unit','sessionId'=>'unit','events'=>[(object)['id'=>'event','occurredAt'=>$now,'updatedAt'=>$now,'metric'=>'INP','value'=>100,'sampleClass'=>'baseline','sampleRate'=>1,'route'=>'/admin/test','device'=>'desktop','browser'=>'Chrome']]];
check(S::json(R::batch($batch))!=='','valid batch');
foreach([[.1,'0.1'],[200.0,'200'],[.000001,'0.000001'],[.1234567890123456,'0.1234567890123456']]as[$v,$want])check(S::decimal($v)===$want,'canonical threshold signature');
$canonical=json_decode(file_get_contents(dirname(__DIR__,3).'/tests/fixtures/frontend_observability/canonical_numbers.json'));
foreach($canonical->cases as$c)check(S::decimal($c->input)===$c->canonical,$c->name);
$case=$canonical->signatureCase;$signature=S::signature(R::config($case->config));check($signature===$case->expectedSignature,'shared signature');check(hash('sha256',$signature)===$case->expectedSha256,'shared signature hash');
$config=json_decode(json_encode(R::defaults()));$config->alerts->consecutiveWindows=2.0;check(R::config($config)['alerts']['consecutiveWindows']===2,'integral JSON floats normalize to integers');$config->alerts->consecutiveWindows=2.5;rejects(fn()=>R::config($config));
foreach(['value'=>-1,'sampleRate'=>0,'device'=>['desktop'],'metric'=>'FID','route'=>'/secret?token=x']as$key=>$value){$copy=json_decode(json_encode($batch));$copy->events[0]->$key=$value;rejects(fn()=>R::batch($copy));}
check(R::allowed(R::defaults(),'qadmin','https://host.test','https://host.test'),'same origin');check(!R::allowed(R::defaults(),'qadmin','https://evil.test','https://host.test'),'cross origin');
rejects(fn()=>R::config((object)['enabled'=>true,'projects'=>[]]));check(R::query(['limit'=>'1000'])['limit']===1000,'1000 limit');rejects(fn()=>R::query(['limit'=>'1001']));
$fixture=json_decode(file_get_contents(dirname(__DIR__,3).'/tests/fixtures/frontend_observability/histogram.json'),true);
foreach($fixture['cases']as$c){if($c['fraction']!==.75)continue;$hist=[];$max=0;foreach($c['values']as$v){$scale=$c['metric']==='CLS'?1000:1;$hist[]=[$v['value']==0?0:1+(int)floor(log1p($v['value']*$scale)/log(1.01)),$v['count']];$max=max($max,$v['value']);}$value=S::histogram($hist,$max,$c['metric']);check($value>=$c['min']&&$value<=$c['max'],$c['name']);}
foreach(['config','save','summary','events','alerts']as$method)check(count((new ReflectionMethod(FrontendController::class,$method))->getAttributes(RequiresPermissions::class))===1,'permission '.$method);
check(count((new ReflectionMethod(FrontendController::class,'ingest'))->getAttributes(PublicRoute::class))===1,'public write-only');
echo "PHP frontend rules, histograms, wire bounds and permission metadata passed\n";
