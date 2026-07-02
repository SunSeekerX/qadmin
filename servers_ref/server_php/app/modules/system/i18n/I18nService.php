<?php

namespace app\modules\system\i18n;

use app\common\Request;
use app\common\Env;

// i18n 核心：t / getCatalog / supportedLangs / parseLang / 请求级语言上下文
// 对齐 NestJS src/common/i18n/i18n.ts。NestJS 用 AsyncLocalStorage 贯穿请求链路，
// 此处用请求级状态替代：中间件解析后写入 $request->i18nLang，并把当前 request 指针
// 设进 $current（请求结束 try/finally 清空），t() 经 getLang() 读取，避免跨请求泄漏
class I18nService
{
    // 当前请求指针，仅在单个请求同步处理期间有效，处理完即清空（替代 ALS，禁止常驻泄漏）
    private static ?Request $current = null;

    // 中间件进入时设置当前 request；t() 内部复用时据此取语言
    public static function setCurrent(?Request $request): void
    {
        self::$current = $request;
    }

    // 默认/兜底语言：优先 env 配置（i18nDefaultLang），回退 locales 内置 DEFAULT_LANG，对齐 NestJS defaultLang()
    private static function defaultLang(): string
    {
        return Env::i18nDefaultLang() ?: Locales::DEFAULT_LANG;
    }

    // 取当前请求语言：优先读 request 上回填的 i18nLang，缺失回退默认语言
    public static function getLang(): string
    {
        $lang = self::$current?->i18nLang;
        return is_string($lang) && $lang !== '' ? $lang : self::defaultLang();
    }

    // 翻译：按当前语言查目录，缺失回退默认语言、再回退 key 本身；支持 {name} 占位
    // 对齐 NestJS：catalogs[lang]?.[key] ?? catalogs[DEFAULT]?.[key] ?? key
    public static function t(?string $key, ?array $args = null): ?string
    {
        $catalogs = Locales::catalogs();
        $lang = self::getLang();
        // key 为 null 时（/t 缺 key）等价 JS catalogs[lang]?.[undefined]，最终落到 ?? key 即 null
        $text = $catalogs[$lang][$key] ?? $catalogs[Locales::DEFAULT_LANG][$key] ?? $key;
        if ($args === null || $text === null) {
            return $text;
        }
        // 占位替换 {name}：args 有则代入字符串，无则保留字面 {name}
        return preg_replace_callback('/\{(\w+)\}/', static function ($m) use ($args) {
            $name = $m[1];
            return isset($args[$name]) ? (string) $args[$name] : '{' . $name . '}';
        }, $text);
    }

    // 取整个语言包（前端 i18n 拉取用）：未知语言回退默认语言目录，对齐 catalogs[lang] || catalogs[defaultLang()]
    public static function getCatalog(string $lang): array
    {
        $catalogs = Locales::catalogs();
        return $catalogs[$lang] ?? $catalogs[self::defaultLang()];
    }

    // 支持的语言列表：Object.keys(catalogs)，保持插入顺序 ['zh-CN','en-US']
    public static function supportedLangs(): array
    {
        return array_keys(Locales::catalogs());
    }

    // 解析 Accept-Language：取首个标签，精确命中优先，再按前缀宽松匹配，否则默认
    // 严格复刻 NestJS quirk：首标签 only、大小写敏感、;q= 不剥离（'en;q=0.9' 命中不了 -> 回退默认；纯 'en' -> 前缀命中 en-US）
    public static function parseLang(string $header): string
    {
        $catalogs = Locales::catalogs();
        $parts = explode(',', $header);
        $first = trim($parts[0]);
        if ($first === '') {
            return self::defaultLang();
        }
        // 精确命中（大小写敏感）
        if (isset($catalogs[$first])) {
            return $first;
        }
        // 前缀宽松匹配：first.split('-')[0]，按目录键插入顺序取首个 startsWith
        $prefix = explode('-', $first)[0];
        foreach (array_keys($catalogs) as $lang) {
            if (str_starts_with($lang, $prefix)) {
                return $lang;
            }
        }
        return self::defaultLang();
    }
}
