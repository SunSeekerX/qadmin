package com.qadmin.modules.infra.api_log;

import java.io.PrintWriter;
import java.io.StringWriter;
import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.LinkedHashMap;
import java.util.Map;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.ApiException;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.IpUtil;
import com.qadmin.common.LogScrub;
import com.qadmin.common.LoginUser;
import com.qadmin.modules.infra.api_log.entity.ApiAccessLog;
import com.qadmin.modules.infra.api_log.entity.ApiErrorLog;
import com.qadmin.modules.system.config.ConfigService;
import jakarta.servlet.http.HttpServletRequest;
import org.aspectj.lang.ProceedingJoinPoint;
import org.aspectj.lang.annotation.Around;
import org.aspectj.lang.annotation.Aspect;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Component;
import org.springframework.web.context.request.RequestContextHolder;
import org.springframework.web.context.request.ServletRequestAttributes;

// API 访问日志切面（对齐 NestJS ApiAccessLogInterceptor）。@Around 切所有 RestController：
// 每个请求异步记录访问日志，服务端异常(status>=500)额外记录错误日志；业务 ApiException 属预期不算错误。
// 热路径，写入一律 fire-and-forget。开关读系统配置 api-access-log-enable（值为 "false" 时关闭）。
@Aspect
@Component
public class ApiAccessLogAspect {

  private static final Logger log = LoggerFactory.getLogger(ApiAccessLogAspect.class);
  // 文本列截断上限（request_params/exception_message/exception_stack_trace 为 text/longtext）
  private static final int MAX_TEXT = 60000;
  private static final int MAX_URL = 255;
  private static final int MAX_UA = 512;
  private static final int MAX_MSG = 512;
  // 开关配置 key（对齐 NestJS env API_ACCESS_LOG_ENABLE）
  private static final String CFG_ENABLE = "api-access-log-enable";

  private final ApiLogService apiLogService;
  private final ConfigService configService;
  private final ObjectMapper mapper;

  public ApiAccessLogAspect(ApiLogService apiLogService, ConfigService configService, ObjectMapper mapper) {
    this.apiLogService = apiLogService;
    this.configService = configService;
    this.mapper = mapper;
  }

  // 切所有 @RestController 的方法（含全部业务端点）
  @Around("@within(org.springframework.web.bind.annotation.RestController)")
  public Object around(ProceedingJoinPoint pjp) throws Throwable {
    // 开关关闭：直接放行不记录（对齐 NestJS env.apiAccessLogEnable）
    if (!enabled()) return pjp.proceed();

    long startNanos = System.nanoTime();
    Object result = null;
    Throwable error = null;
    try {
      result = pjp.proceed();
      return result;
    } catch (Throwable e) {
      error = e;
      throw e;
    } finally {
      // 日志落库不能影响主流程：任何异常打印堆栈后忽略
      try {
        record(pjp, startNanos, result, error);
      } catch (Exception e) {
        log.error("[apiAccessLog] 记录访问日志失败", e);
      }
    }
  }

  // 读开关：配置值为 "false" 时关闭，缺失/其它值默认开启（对齐 NestJS process.env !== 'false'）
  private boolean enabled() {
    String v = configService.lazyFindByConfigKey(CFG_ENABLE);
    return !"false".equalsIgnoreCase(v);
  }

  private void record(ProceedingJoinPoint pjp, long startNanos, Object result, Throwable error) {
    HttpServletRequest request = currentRequest();
    if (request == null) return;

    LoginUser user = AuthHolder.get();
    int userId = (user != null && user.getUserId() != null) ? user.getUserId() : 0;
    String ip = IpUtil.getReqIp(request);
    String url = truncate(request.getRequestURI(), MAX_URL);
    String ua = truncate(request.getHeader("user-agent"), MAX_UA);
    String params = truncate(buildParam(request, pjp), MAX_TEXT);

    ApiAccessLog access = new ApiAccessLog();
    access.setUserId(userId);
    access.setRequestMethod(request.getMethod());
    access.setRequestUrl(url);
    access.setRequestParams(params);
    access.setUserIp(ip);
    access.setUserAgent(ua);
    access.setDuration((int) ((System.nanoTime() - startNanos) / 1_000_000));
    access.setCreateTime(LocalDateTime.now(ZoneOffset.UTC));

    if (error == null) {
      // 成功：经 GlobalResponseAdvice 包成 {code:200,msg:"Ok"}，HTTP 200
      access.setStatus(200);
      access.setResultCode(200);
      access.setResultMsg("Ok");
    } else if (error instanceof ApiException ae) {
      // 业务异常：HTTP=httpStatus，业务码=errCode（对齐 GlobalExceptionHandler）
      access.setStatus(ae.getHttpStatus());
      access.setResultCode(ae.getErrCode());
      access.setResultMsg(truncate(ae.getMessage(), MAX_MSG));
    } else {
      // 服务端异常：HTTP 200 + code 500（对齐 GlobalExceptionHandler.handleOther）
      access.setStatus(500);
      access.setResultCode(500);
      access.setResultMsg(truncate(error.getMessage(), MAX_MSG));
    }

    apiLogService.addAccessLog(access);

    // 仅服务端异常(status>=500)写错误日志（业务 ApiException status 为 200/401，预期内不记）
    if (error != null && access.getStatus() >= 500) {
      ApiErrorLog err = new ApiErrorLog();
      err.setUserId(userId);
      err.setRequestMethod(request.getMethod());
      err.setRequestUrl(url);
      err.setRequestParams(params);
      err.setUserIp(ip);
      err.setUserAgent(ua);
      err.setExceptionName(error.getClass().getSimpleName());
      err.setExceptionMessage(truncate(error.getMessage(), MAX_TEXT));
      err.setExceptionStackTrace(truncate(stackTrace(error), MAX_TEXT));
      err.setProcessStatus("0");
      err.setCreateTime(LocalDateTime.now(ZoneOffset.UTC));
      apiLogService.addErrorLog(err);
    }
  }

  // 拼请求参数 JSON：{params,query,body}（对齐 NestJS request.params/query/body）
  private String buildParam(HttpServletRequest request, ProceedingJoinPoint pjp) {
    Map<String, Object> data = new LinkedHashMap<>();
    Map<String, String[]> paramMap = request.getParameterMap();
    Map<String, Object> query = new LinkedHashMap<>();
    for (Map.Entry<String, String[]> e : paramMap.entrySet()) {
      String[] v = e.getValue();
      query.put(e.getKey(), v != null && v.length == 1 ? v[0] : v);
    }
    // path 变量与 query 无法精确区分，统一放入 query；params 留空（前端只读展示用）
    data.put("params", new LinkedHashMap<>());
    data.put("query", query);
    data.put("body", extractBody(pjp));
    // 写库前按字段名 denylist 递归脱敏，防密码/第三方密钥落 request_params（对齐 NestJS scrubSensitiveData）
    // 先转 Jackson 树成纯 Map/List（body POJO 字段→map key），再 scrub，命中字段整值打码
    Object tree = mapper.convertValue(data, Object.class);
    return toJson(LogScrub.scrub(tree));
  }

  // 从方法实参取 body 对象（只序列化业务 DTO，跳过 Servlet 基础类型）
  private Object extractBody(ProceedingJoinPoint pjp) {
    Object[] args = pjp.getArgs();
    if (args == null) return new LinkedHashMap<>();
    for (Object arg : args) {
      if (arg == null) continue;
      if (arg instanceof jakarta.servlet.ServletRequest) continue;
      if (arg instanceof jakarta.servlet.ServletResponse) continue;
      if (arg.getClass().getName().startsWith("com.qadmin")) return arg;
    }
    return new LinkedHashMap<>();
  }

  private String stackTrace(Throwable e) {
    StringWriter sw = new StringWriter();
    e.printStackTrace(new PrintWriter(sw));
    return sw.toString();
  }

  private String truncate(String s, int max) {
    if (s == null) return "";
    return s.length() <= max ? s : s.substring(0, max);
  }

  private String toJson(Object obj) {
    if (obj == null) return null;
    try {
      return mapper.writeValueAsString(obj);
    } catch (Exception e) {
      log.error("[apiAccessLog] 序列化失败", e);
      return null;
    }
  }

  private HttpServletRequest currentRequest() {
    var attrs = RequestContextHolder.getRequestAttributes();
    if (attrs instanceof ServletRequestAttributes sra) return sra.getRequest();
    return null;
  }
}
