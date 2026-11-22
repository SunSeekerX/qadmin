package com.qadmin.common.aspect;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.LinkedHashMap;
import java.util.Map;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.IpUtil;
import com.qadmin.common.LogScrub;
import com.qadmin.common.LoginUser;
import com.qadmin.common.anno.OperLog;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.monitor.log.LogService;
import jakarta.servlet.http.HttpServletRequest;
import org.aspectj.lang.ProceedingJoinPoint;
import org.aspectj.lang.annotation.Around;
import org.aspectj.lang.annotation.Aspect;
import org.aspectj.lang.reflect.MethodSignature;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Component;
import org.springframework.web.context.request.RequestContextHolder;
import org.springframework.web.context.request.ServletRequestAttributes;

// 操作日志切面（对齐 NestJS OperationLogInterceptor）。@Around 拿返回值/异常，落 oper_log
// 仅在已登录（AuthHolder 有值）时记录，与 NestJS request.user 判定一致
@Aspect
@Component
public class OperLogAspect {

  private static final Logger log = LoggerFactory.getLogger(OperLogAspect.class);
  // operTime 格式 YYYY-MM-DDTHH:mm:ss（墙钟，对齐 NestJS moment().format）
  private static final DateTimeFormatter OPER_TIME_FMT = DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss");

  private final LogService logService;
  private final ObjectMapper mapper;
  private final AppProperties props;

  public OperLogAspect(LogService logService, ObjectMapper mapper, AppProperties props) {
    this.logService = logService;
    this.mapper = mapper;
    this.props = props;
  }

  @Around("@annotation(operLog)")
  public Object around(ProceedingJoinPoint pjp, OperLog operLog) throws Throwable {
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
        record(pjp, operLog, result, error);
      } catch (Exception e) {
        log.error("[operLog] 记录操作日志失败", e);
      }
    }
  }

  private void record(ProceedingJoinPoint pjp, OperLog operLog, Object result, Throwable error) {
    LoginUser user = AuthHolder.get();
    // 未登录不记录（对齐 NestJS if (request.user)）
    if (user == null || user.getUserId() == null) return;

    HttpServletRequest request = currentRequest();
    if (request == null) return;

    MethodSignature sig = (MethodSignature) pjp.getSignature();
    String className = sig.getDeclaringType().getSimpleName();
    String handlerName = sig.getName();

    com.qadmin.modules.monitor.log.entity.OperLog row = new com.qadmin.modules.monitor.log.entity.OperLog();
    row.setTitle(operLog.title());
    row.setBusinessType(operLog.businessType());
    row.setRequestMethod(request.getMethod().toUpperCase());
    row.setMethod(className + "." + handlerName + "()");
    // operName/deptName 取自登录态（拦截器已从 Redis 装载，等价 NestJS 读 adminUserName/adminDeptName）
    row.setOperName(user.getUserName() == null ? "未知" : user.getUserName());
    row.setDeptName(user.getDeptName() == null ? "" : user.getDeptName());
    String ip = IpUtil.getReqIp(request);
    row.setOperUrl(request.getRequestURI());
    row.setOperIp(ip);
    row.setOperLocation(IpUtil.getLocation(ip, props.isIpLocationEnable()));

    // 请求参数（params + query + body）
    if (operLog.isSaveRequestData()) {
      row.setOperParam(buildParam(request, pjp));
    }

    // 成功/失败：无异常视为成功（对齐 NestJS data.code===200 / StreamableFile）
    if (error == null) {
      row.setStatus(0);
    } else {
      row.setStatus(1);
      row.setErrorMsg(error.getMessage());
    }

    // 返回值
    if (operLog.isSaveResponseData() && error == null) {
      row.setJsonResult(toJson(result));
    }

    row.setOperTime(LocalDateTime.parse(LocalDateTime.now(ZoneOffset.UTC).format(OPER_TIME_FMT), OPER_TIME_FMT));
    logService.addOperLog(row);
  }

  // 拼请求参数 JSON：{params,query,body}（对齐 NestJS request.params/query/body）
  private String buildParam(HttpServletRequest request, ProceedingJoinPoint pjp) {
    Map<String, Object> data = new LinkedHashMap<>();
    // path 变量 + query/form 参数无法精确区分，统一放入 query（前端只读展示用）
    Map<String, String[]> paramMap = request.getParameterMap();
    Map<String, Object> query = new LinkedHashMap<>();
    for (Map.Entry<String, String[]> e : paramMap.entrySet()) {
      String[] v = e.getValue();
      query.put(e.getKey(), v != null && v.length == 1 ? v[0] : v);
    }
    data.put("params", new LinkedHashMap<>());
    data.put("query", query);
    // body：取 @RequestBody 参数对象（InputStream 已被消费，从方法实参取）
    data.put("body", extractBody(pjp));
    // 写库前按字段名 denylist 递归脱敏，防密码/第三方密钥落 oper_param（对齐 NestJS scrubSensitiveData）
    // 先转 Jackson 树成纯 Map/List（body POJO 字段→map key），再 scrub，命中字段整值打码
    Object tree = mapper.convertValue(data, Object.class);
    return toJson(LogScrub.scrub(tree));
  }

  // 从方法实参取 body 对象（跳过 Servlet 基础类型 request/response）
  private Object extractBody(ProceedingJoinPoint pjp) {
    Object[] args = pjp.getArgs();
    if (args == null) return new LinkedHashMap<>();
    for (Object arg : args) {
      if (arg == null) continue;
      if (arg instanceof jakarta.servlet.ServletRequest) continue;
      if (arg instanceof jakarta.servlet.ServletResponse) continue;
      String pkg = arg.getClass().getName();
      // 只序列化业务 DTO（com.qadmin 包内），跳过框架类型
      if (pkg.startsWith("com.qadmin")) return arg;
    }
    return new LinkedHashMap<>();
  }

  private String toJson(Object obj) {
    if (obj == null) return null;
    try {
      return mapper.writeValueAsString(obj);
    } catch (Exception e) {
      log.error("[operLog] 序列化失败", e);
      return null;
    }
  }

  private HttpServletRequest currentRequest() {
    var attrs = RequestContextHolder.getRequestAttributes();
    if (attrs instanceof ServletRequestAttributes sra) return sra.getRequest();
    return null;
  }
}
