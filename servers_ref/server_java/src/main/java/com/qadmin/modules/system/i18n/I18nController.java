package com.qadmin.modules.system.i18n;

import java.util.List;
import java.util.Map;

import com.qadmin.common.DataObj;
import com.qadmin.common.LocaleContext;
import com.qadmin.common.anno.Public;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// 国际化控制器（对齐 NestJS i18n.controller.ts，路由前缀 system/i18n，三端点全公开）
@RestController
@RequestMapping("system/i18n")
public class I18nController {

  // 支持的语言列表，公开（对齐 langs → {data:[...]}）
  @Public
  @GetMapping("/langs")
  public DataObj<List<String>> langs() {
    return DataObj.create(I18nMessages.supportedLangs());
  }

  // 某语言的完整文案包，前端 i18n 拉取，公开（对齐 catalog → {data:{...}}）
  @Public
  @GetMapping("/catalog/{lang}")
  public DataObj<Map<String, String>> catalog(@PathVariable String lang) {
    return DataObj.create(I18nMessages.getCatalog(lang));
  }

  // 翻译单个 key，公开。语言走 LocaleContext（LocaleInterceptor 已按 I18N_FORCE_LANG/I18N_ENABLED/默认语言协商好），
  // 而非裸读 Accept-Language——使强制锁语言/关闭协商对 /t 同样生效（对齐 NestJS I18nMiddleware）
  @Public
  @GetMapping("/t")
  public DataObj<String> translate(@RequestParam String key) {
    String lang = LocaleContext.get();
    return DataObj.create(I18nMessages.t(lang, key, null));
  }
}
