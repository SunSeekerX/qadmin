<?php
namespace app\modules\monitor\frontend;
use Workerman\Connection\TcpConnection;

// Narrow pre-parser limit; other routes keep Workerman's existing upload limits.
final class FrontendHttp extends \Workerman\Protocols\Http
{
    public static function input(string $buffer,TcpConnection $connection):int {
        $headerEnd=strpos($buffer,"\r\n\r\n");
        if($headerEnd!==false){
            $first=substr($buffer,0,(int)strpos($buffer,"\r\n"));
            $path=preg_quote(rtrim(getenv('API_GLOBAL_PREFIX')?:'/api-php','/').'/monitor/frontend/events','~');
            if(preg_match('~^POST '.$path.'(?:\?[^ ]*)? HTTP/1\.[01]$~D',$first)){
                $header=substr($buffer,0,$headerEnd);$size=0;
                if(preg_match('/\r\nContent-Length:\s*(\d+)/i',$header,$m))$size=(float)$m[1];
                elseif(preg_match('/\r\nTransfer-Encoding:\s*chunked\s*(?:\r\n|$)/i',$header)){
                    $at=$headerEnd+4;$length=strlen($buffer);
                    while($at<$length){$end=strpos($buffer,"\r\n",$at);if($end===false)break;$line=explode(';',substr($buffer,$at,$end-$at),2)[0];if(!ctype_xdigit($line))break;$chunk=hexdec($line);$size+=$chunk;if($size>65536||$chunk===0)break;$at=$end+2+(int)$chunk+2;}
                }
                if($size>65536){$body='{"code":413,"msg":"telemetry exceeds 64 KiB"}';$connection->close("HTTP/1.1 413 Payload Too Large\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: ".strlen($body)."\r\n\r\n".$body,true);return 0;}
            }
        }
        return parent::input($buffer,$connection);
    }
}
