<?php

namespace app\modules\system\i18n;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\PublicRoute;

// 国际化控制器（薄壳）。三个接口全部公开（对齐 NestJS @Public），无鉴权/权限/日志
class I18nController
{
    // 支持的语言列表，公开：data = ['zh-CN','en-US']
    #[PublicRoute]
    public function langs(Request $request): Response
    {
        return Result::data(I18nService::supportedLangs());
    }

    // 某语言的完整文案包，前端 i18n 拉取，公开：未知语言回退默认语言目录
    #[PublicRoute]
    public function catalog(Request $request, string $lang): Response
    {
        return Result::data(I18nService::getCatalog($lang));
    }

    // 翻译单个 key（按 Accept-Language 解析出的请求语言），公开
    // 缺 key 时对齐 JS：t(undefined) -> data:undefined -> JSON 丢弃 data 字段，仅返回 {code,msg}
    #[PublicRoute]
    public function translate(Request $request): Response
    {
        $key = $request->get('key');
        $key = is_string($key) ? $key : null;
        $text = I18nService::t($key);
        return $text === null ? Result::ok() : Result::data($text);
    }
}
