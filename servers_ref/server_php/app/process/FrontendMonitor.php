<?php
namespace app\process;
use Workerman\Timer;
use Workerman\Worker;
use app\common\Logger;
use app\modules\monitor\frontend\FrontendService;
final class FrontendMonitor {
    private ?int $timer=null;
    public function onWorkerStart(Worker $worker):void {$this->timer=Timer::add(10,function(){try{FrontendService::maintain();}catch(\Throwable $e){Logger::error('frontend',$e->__toString());}});}
    public function onWorkerStop(Worker $worker):void {if($this->timer!==null)Timer::del($this->timer);}
}
