<?php

namespace app\common;

// 业务异常，复刻 NestJS ApiException(msg, errCode, bizCode) 的 httpStatus / errCode 语义：
// ApiException('x')           -> http 200, body code 500（业务失败默认；msg 为已渲染人话）
// ApiException('x', 401)      -> http 200, body code 401（会话/权限一律 401）
// ApiException('x', 500)      -> http 200, body code 500（与默认等价）
// ApiException('x', 400)      -> http 400, body code 400
// ApiException('x', 403)      -> http 403, body code 403（其它按 HTTP 语义）
// 第三参 $bizCode = 对外语义错误码（语言无关，序列化到信封 errCode 字段，客户端可 key off 它），
//   仅 BizErrors::bizError 抛出时带；统一注册见 app\modules\system\i18n\BizErrors
class ApiException extends \RuntimeException
{
    // 信封 code（粗粒度状态码 200/401/500/...，前端按它判成功/重登）
    private int $errCode;
    private int $httpStatus;
    // 对外语义码（null=无语义码，不填信封 errCode 字段）
    private ?string $bizCode;

    public function __construct(string $msg, ?int $errCode = null, ?string $bizCode = null)
    {
        parent::__construct($msg);
        // 401/500 一律走 http 200（业务/会话失败用 body code 表达），其余按 HTTP 语义
        if ($errCode === 401) {
            $this->httpStatus = 200;
            $this->errCode = 401;
        } elseif ($errCode === 500) {
            $this->httpStatus = 200;
            $this->errCode = 500;
        } else {
            $this->httpStatus = $errCode ?? 200;
            $this->errCode = $errCode ?? 500;
        }
        // HTTP 400 对齐 NestJS 全局 ValidationPipe 语义：校验失败信封一律带 errCode=VALIDATION_FAILED
        // （未显式传 bizCode 时默认补上；bizError 显式传的语义码优先保留）
        if ($this->httpStatus === 400 && $bizCode === null) {
            $bizCode = 'VALIDATION_FAILED';
        }
        $this->bizCode = $bizCode;
    }

    public function getErrCode(): int
    {
        return $this->errCode;
    }

    public function getHttpStatus(): int
    {
        return $this->httpStatus;
    }

    // 对外语义码，null 表示无语义码（不填信封 errCode 字段）
    public function getBizCode(): ?string
    {
        return $this->bizCode;
    }
}
