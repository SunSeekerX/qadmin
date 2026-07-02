package com.qadmin.common;

import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.stereotype.Component;
import org.springframework.web.method.HandlerMethod;
import org.springframework.web.servlet.HandlerInterceptor;

import java.nio.charset.StandardCharsets;

// 防重复提交（对齐 NestJS guards.ts RepeatSubmitGuard）：仅拦带 @RepeatSubmit 的端点。
// key = userId + method + uri；value = 请求体+query 的 JSON。SET NX 抢到即放行；
// 抢不到再比对 value：仅当 body+query 与缓存**完全相同**才判重复提交（不同内容的请求放行，对齐 NestJS）。
// 放在鉴权之后（依赖 AuthHolder 拿 userId）。body 由 ContentCachingFilter 预读缓存，读取不消费 controller 的 body。
@Component
public class RepeatSubmitInterceptor implements HandlerInterceptor {

  private final RedisService redis;

  public RepeatSubmitInterceptor(RedisService redis) {
    this.redis = redis;
  }

  @Override
  public boolean preHandle(HttpServletRequest req, HttpServletResponse resp, Object handler) {
    if (!(handler instanceof HandlerMethod hm)) return true;
    RepeatSubmit anno = hm.getMethodAnnotation(RepeatSubmit.class);
    if (anno == null) return true;

    Integer userId = AuthHolder.userId();
    String identifier = (userId == null ? "anon" : userId) + ":" + req.getMethod() + ":" + req.getRequestURI();
    String key = SysRedisKeys.adminRepeat(identifier);

    String body = "";
    if (req instanceof CachedBodyRequestWrapper cached) {
      body = new String(cached.getCachedBody(), StandardCharsets.UTF_8);
    }
    String query = req.getQueryString() == null ? "" : req.getQueryString();
    String payload = body + "|" + query;

    // 第一个请求抢到锁放行；窗口内再来同 key 的请求比对内容：payload 完全相同才拒（对齐 NestJS cache===dataString）
    if (redis.setNxPx(key, payload, anno.interval() * 1000L)) return true;
    String cachedPayload = redis.get(key);
    if (payload.equals(cachedPayload)) {
      throw new ApiException("不允许重复提交，请稍后再试");
    }
    return true;
  }
}
