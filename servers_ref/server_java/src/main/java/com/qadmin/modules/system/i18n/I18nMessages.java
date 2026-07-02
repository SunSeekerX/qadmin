package com.qadmin.modules.system.i18n;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

// 国际化文案目录 + 查询（对齐 NestJS common/i18n/locales.ts + i18n.ts，等价芋道 message_xxx.properties）
// 新增语言：往 CATALOGS 加一个 key；新增文案：各语言都补同一 key
public final class I18nMessages {

  private I18nMessages() {}

  public static final String DEFAULT_LANG = "zh-CN";

  // 占位符 {name} 匹配（对齐 NestJS /\{(\w+)\}/g）
  private static final Pattern PLACEHOLDER = Pattern.compile("\\{(\\w+)\\}");

  // 语言目录：lang -> (key -> text)。保持插入序，与 NestJS catalogs 完全一致
  private static final Map<String, Map<String, String>> CATALOGS = new LinkedHashMap<>();

  static {
    Map<String, String> zh = new LinkedHashMap<>();
    zh.put("common.success", "操作成功");
    zh.put("common.fail", "操作失败");
    zh.put("common.unauthorized", "登录状态已过期");
    zh.put("common.forbidden", "暂无权限访问，请联系管理员");
    zh.put("common.not_found", "请求的资源不存在");
    zh.put("user.not_exist", "用户不存在");
    zh.put("user.password_error", "用户名或密码错误");
    zh.put("user.disabled", "账号已被停用");
    zh.put("captcha.error", "验证码错误");
    zh.put("tenant.not_exist", "租户不存在");
    zh.put("tenant.disabled", "租户【{name}】已被停用");
    zh.put("tenant.expired", "租户【{name}】已过期");
    zh.put("tenant.missing", "租户标识缺失，请选择租户后登录");
    zh.put("tenant.changed", "租户信息已变更，请重新登录");
    zh.put("user.info_changed", "用户信息已被修改");
    zh.put("user.not_exist_or_deleted", "用户不存在或已被删除");
    zh.put("common.validation_failed", "请求参数校验失败");
    // 校验文案：按 class-validator 约束名命名 + {property} 占位，与 NestJS 权威 locales.ts 逐字一致（跨后端统一）
    // DTO 不写显式 message，由 GlobalExceptionHandler 按约束名映射到这些键并插入字段名
    zh.put("validation.isNotEmpty", "{property} 不能为空");
    zh.put("validation.isString", "{property} 必须是字符串");
    zh.put("validation.isNumber", "{property} 必须是数字");
    zh.put("validation.isInt", "{property} 必须是整数");
    zh.put("validation.isBoolean", "{property} 必须是布尔值");
    zh.put("validation.isArray", "{property} 必须是数组");
    zh.put("validation.isObject", "{property} 必须是对象");
    zh.put("validation.isEmail", "{property} 必须是合法邮箱");
    zh.put("validation.isEnum", "{property} 取值不在允许范围");
    zh.put("validation.min", "{property} 小于允许的最小值");
    zh.put("validation.max", "{property} 超过允许的最大值");
    zh.put("validation.minLength", "{property} 长度不足");
    zh.put("validation.maxLength", "{property} 长度超出限制");
    zh.put("validation.matches", "{property} 格式不正确");
    CATALOGS.put("zh-CN", zh);

    Map<String, String> en = new LinkedHashMap<>();
    en.put("common.success", "Success");
    en.put("common.fail", "Operation failed");
    en.put("common.unauthorized", "Login expired");
    en.put("common.forbidden", "No permission, please contact admin");
    en.put("common.not_found", "Resource not found");
    en.put("user.not_exist", "User not found");
    en.put("user.password_error", "Wrong username or password");
    en.put("user.disabled", "Account disabled");
    en.put("captcha.error", "Captcha error");
    en.put("tenant.not_exist", "Tenant not found");
    en.put("tenant.disabled", "Tenant [{name}] disabled");
    en.put("tenant.expired", "Tenant [{name}] expired");
    en.put("tenant.missing", "Tenant identifier missing, please select a tenant to log in");
    en.put("tenant.changed", "Tenant changed, please log in again");
    en.put("user.info_changed", "User info has been changed");
    en.put("user.not_exist_or_deleted", "User not found or deleted");
    en.put("common.validation_failed", "Validation failed");
    // 校验文案：按 class-validator 约束名 + {property}，与 NestJS 权威逐字一致
    en.put("validation.isNotEmpty", "{property} should not be empty");
    en.put("validation.isString", "{property} must be a string");
    en.put("validation.isNumber", "{property} must be a number");
    en.put("validation.isInt", "{property} must be an integer");
    en.put("validation.isBoolean", "{property} must be a boolean");
    en.put("validation.isArray", "{property} must be an array");
    en.put("validation.isObject", "{property} must be an object");
    en.put("validation.isEmail", "{property} must be a valid email");
    en.put("validation.isEnum", "{property} is not a valid value");
    en.put("validation.min", "{property} is less than the minimum");
    en.put("validation.max", "{property} exceeds the maximum");
    en.put("validation.minLength", "{property} is too short");
    en.put("validation.maxLength", "{property} is too long");
    en.put("validation.matches", "{property} format is invalid");
    CATALOGS.put("en-US", en);
  }

  // 翻译（无 lang 重载）：用当前请求 locale（LocaleContext.get()）渲染，缺失回退默认语言→key
  // 响应序列化最后一刻调用，对齐 i18n 契约「代码只抛 key，渲染在出口」
  public static String t(String key, Map<String, Object> args) {
    return t(com.qadmin.common.LocaleContext.get(), key, args);
  }

  // 翻译（无 lang 无 args 重载）：纯 key 文案
  public static String t(String key) {
    return t(com.qadmin.common.LocaleContext.get(), key, null);
  }

  // 翻译：按指定语言查目录，缺失回退默认语言、再回退 key 本身；支持 {name} 占位（对齐 NestJS t）
  public static String t(String lang, String key, Map<String, Object> args) {
    Map<String, String> catalog = CATALOGS.get(lang);
    String text = catalog == null ? null : catalog.get(key);
    if (text == null) text = CATALOGS.get(DEFAULT_LANG).get(key);
    if (text == null) text = key;
    if (args == null || args.isEmpty()) return text;
    Matcher m = PLACEHOLDER.matcher(text);
    StringBuilder sb = new StringBuilder();
    while (m.find()) {
      String name = m.group(1);
      Object val = args.get(name);
      m.appendReplacement(sb, Matcher.quoteReplacement(val != null ? String.valueOf(val) : "{" + name + "}"));
    }
    m.appendTail(sb);
    return sb.toString();
  }

  // 取整个语言包（前端 i18n 拉取用，对齐 getCatalog，缺失回退默认语言）
  public static Map<String, String> getCatalog(String lang) {
    Map<String, String> catalog = CATALOGS.get(lang);
    return catalog != null ? catalog : CATALOGS.get(DEFAULT_LANG);
  }

  // 支持的语言列表（对齐 supportedLangs）
  public static List<String> supportedLangs() {
    return new ArrayList<>(CATALOGS.keySet());
  }

  // 解析 Accept-Language：取首个语言标签，精确命中优先，再按前缀宽松匹配，否则默认（对齐 NestJS parseLang）
  public static String parseLang(String header) {
    if (header == null || header.isEmpty()) return DEFAULT_LANG;
    String first = header.split(",")[0].trim();
    if (first.isEmpty()) return DEFAULT_LANG;
    if (CATALOGS.containsKey(first)) return first;
    String prefix = first.split("-")[0];
    for (String lang : CATALOGS.keySet()) {
      if (lang.startsWith(prefix)) return lang;
    }
    return DEFAULT_LANG;
  }
}
