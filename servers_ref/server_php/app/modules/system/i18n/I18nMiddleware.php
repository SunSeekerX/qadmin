<?php

namespace app\modules\system\i18n;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use app\common\Env;

// i18n 中间件，置于所有路由前建立请求级语言上下文，对齐 NestJS I18nMiddleware（全局 forRoutes('{*splat}')）
// Workerman 是常驻多请求 worker，无 Node AsyncLocalStorage：改为请求级状态——
// 把解析出的语言回填到 request，并把当前 request 设进 I18nService，请求结束 finally 清空，杜绝跨请求泄漏
class I18nMiddleware implements MiddlewareInterface
{
    public function process(Request $request, callable $handler): Response
    {
        // 关闭协商或强制锁定：固定单语言（如只对中国大陆，设 I18N_ENABLED=false 全程走中文）
        if (!Env::i18nEnabled() || Env::i18nForceLang() !== '') {
            $request->i18nLang = Env::i18nForceLang() ?: Env::i18nDefaultLang();
        } else {
            $raw = (string) ($request->header('accept-language') ?? '');
            // 回填到 request（控制器可直接读），并设为当前上下文供 t() 复用
            $request->i18nLang = I18nService::parseLang($raw);
        }
        I18nService::setCurrent($request);
        try {
            return $handler($request);
        } finally {
            // 同步处理完立即清空，避免常驻 worker 把本请求语言泄漏到下一请求
            I18nService::setCurrent(null);
        }
    }
}
