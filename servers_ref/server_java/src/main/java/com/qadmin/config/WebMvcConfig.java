package com.qadmin.config;

import com.qadmin.common.AuthInterceptor;
import com.qadmin.common.DemoEnvInterceptor;
import com.qadmin.common.HealthController;
import com.qadmin.common.LocaleInterceptor;
import com.qadmin.common.RepeatSubmitInterceptor;
import com.qadmin.modules.system.tenant.TenantInterceptor;
import com.qadmin.modules.system.tenant.TenantSecurityInterceptor;
import org.springframework.web.servlet.config.annotation.CorsRegistry;
import org.springframework.web.servlet.config.annotation.InterceptorRegistry;
import org.springframework.web.servlet.config.annotation.PathMatchConfigurer;
import org.springframework.web.servlet.config.annotation.ResourceHandlerRegistry;
import org.springframework.web.servlet.config.annotation.WebMvcConfigurer;
import org.springframework.context.annotation.Configuration;

// 全局前缀 /api-java（健康检查除外）、拦截器链、CORS、上传静态资源
@Configuration
public class WebMvcConfig implements WebMvcConfigurer {

  private final AppProperties props;
  private final TenantInterceptor tenantInterceptor;
  private final LocaleInterceptor localeInterceptor;
  private final DemoEnvInterceptor demoEnvInterceptor;
  private final AuthInterceptor authInterceptor;
  private final RepeatSubmitInterceptor repeatSubmitInterceptor;
  private final TenantSecurityInterceptor tenantSecurityInterceptor;

  public WebMvcConfig(AppProperties props, TenantInterceptor tenantInterceptor,
                      LocaleInterceptor localeInterceptor, DemoEnvInterceptor demoEnvInterceptor,
                      AuthInterceptor authInterceptor, RepeatSubmitInterceptor repeatSubmitInterceptor,
                      TenantSecurityInterceptor tenantSecurityInterceptor) {
    this.props = props;
    this.tenantInterceptor = tenantInterceptor;
    this.localeInterceptor = localeInterceptor;
    this.demoEnvInterceptor = demoEnvInterceptor;
    this.authInterceptor = authInterceptor;
    this.repeatSubmitInterceptor = repeatSubmitInterceptor;
    this.tenantSecurityInterceptor = tenantSecurityInterceptor;
  }

  // 给所有 @RestController 加前缀（健康检查 HealthController 除外，保持根路径 /）
  @Override
  public void configurePathMatch(PathMatchConfigurer configurer) {
    configurer.addPathPrefix(props.getApiPrefix(), clazz -> clazz != HealthController.class);
  }

  // 拦截整个 API 前缀，按注册顺序执行 preHandle（afterCompletion 逆序）：
  // 1) TenantInterceptor          解析 tenant-id 头/域名 → TenantContext.headerTenantId（前置于鉴权）
  // 2) LocaleInterceptor          协商请求语言 → LocaleContext（鉴权前，保证鉴权异常也按 locale 渲染）
  // 3) DemoEnvInterceptor         演示环境写拦截（鉴权前更早拒，节省鉴权开销）
  // 4) AuthInterceptor            JWT 鉴权 + 权限校验 + 据 JWT 设权威隔离上下文；@Public 跳过
  // 5) RepeatSubmitInterceptor    防重复提交（鉴权后，依赖 AuthHolder 拿 userId 拼标识）
  // 6) TenantSecurityInterceptor  header↔JWT 一致性 + 租户合法性 + 平台超管按 header 切租户（鉴权之后）
  @Override
  public void addInterceptors(InterceptorRegistry registry) {
    String pattern = props.getApiPrefix() + "/**";
    registry.addInterceptor(tenantInterceptor).addPathPatterns(pattern);
    registry.addInterceptor(localeInterceptor).addPathPatterns(pattern);
    registry.addInterceptor(demoEnvInterceptor).addPathPatterns(pattern);
    registry.addInterceptor(authInterceptor).addPathPatterns(pattern);
    registry.addInterceptor(repeatSubmitInterceptor).addPathPatterns(pattern);
    registry.addInterceptor(tenantSecurityInterceptor).addPathPatterns(pattern);
  }

  // 上传文件静态服务（不在前缀下、不鉴权），url /upload/** → 共享 uploads 目录
  @Override
  public void addResourceHandlers(ResourceHandlerRegistry registry) {
    String path = props.getUploadPath();
    if (path != null && !path.isBlank()) {
      String location = path.endsWith("/") ? path : path + "/";
      registry.addResourceHandler("/upload/**").addResourceLocations("file:" + location);
    }
  }

  @Override
  public void addCorsMappings(CorsRegistry registry) {
    registry.addMapping("/**")
        .allowedOriginPatterns("*")
        .allowedMethods("GET", "POST", "PUT", "DELETE", "OPTIONS")
        .allowedHeaders("*")
        .exposedHeaders("*")
        .allowCredentials(true)
        .maxAge(86400);
  }
}
