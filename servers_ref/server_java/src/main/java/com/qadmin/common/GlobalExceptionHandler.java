package com.qadmin.common;

import java.util.Map;

import com.fasterxml.jackson.databind.node.ObjectNode;
import com.qadmin.modules.system.i18n.I18nMessages;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.http.ResponseEntity;
import org.springframework.validation.FieldError;
import org.springframework.web.bind.MethodArgumentNotValidException;
import org.springframework.web.bind.MissingServletRequestParameterException;
import org.springframework.web.bind.annotation.ExceptionHandler;
import org.springframework.web.bind.annotation.RestControllerAdvice;

// 全局异常 → 扁平 {code,msg}。所有 catch 到的错误打印完整堆栈（CLAUDE.md 规定）
// i18n 错误码契约（docs/architecture.md 第4节）：ApiException.msg 已是渲染好的人话（业务异常由 BizErrors.bizError 抛出时按当前 locale t() 渲染）；
// bizCode 非空时在错误体加语言无关字段 errCode=语义码（如 CAPTCHA_ERROR），供前端 key off；无语义码的 literal 异常只返 {code,msg}
@RestControllerAdvice
public class GlobalExceptionHandler {

  private static final Logger log = LoggerFactory.getLogger(GlobalExceptionHandler.class);

  private final FlatResponse flat;

  public GlobalExceptionHandler(FlatResponse flat) {
    this.flat = flat;
  }

  @ExceptionHandler(ApiException.class)
  public ResponseEntity<ObjectNode> handleApi(ApiException e) {
    String bizCode = e.getBizCode();
    // msg 已渲染好（bizError 用 t() 按当前 locale 渲染），直接输出；bizCode 非空才带 errCode 字段
    if (bizCode != null) {
      return ResponseEntity.status(e.getHttpStatus()).body(flat.error(e.getErrCode(), e.getMessage(), bizCode));
    }
    return ResponseEntity.status(e.getHttpStatus()).body(flat.error(e.getErrCode(), e.getMessage()));
  }

  // 参数校验失败：统一带语义码 VALIDATION_FAILED(code 400)，文案按 locale 翻译
  // 解析口径对齐 NestJS error_code.ts validationError：① DTO 显式 message 是 catalog key → 翻译；
  // ② 否则按约束名映射 validation.<约束>（与权威同一套 class-validator 约束键 + {property} 插值）；③ 回退原文/通用
  @ExceptionHandler(MethodArgumentNotValidException.class)
  public ResponseEntity<ObjectNode> handleValid(MethodArgumentNotValidException e) {
    FieldError fe = e.getBindingResult().getFieldError();
    String property = fe != null ? fe.getField() : "";
    Map<String, Object> args = Map.of("property", property);
    String raw = fe != null ? fe.getDefaultMessage() : null;
    String constraintCode = fe != null ? fe.getCode() : null;
    String msg = resolveValidationMsg(raw, constraintCode, args);
    ApiException api = new ApiException(msg, 400, "VALIDATION_FAILED");
    return ResponseEntity.status(api.getHttpStatus()).body(flat.error(api.getErrCode(), api.getMessage(), api.getBizCode()));
  }

  // 缺少必需参数：归入 VALIDATION_FAILED，复用 validation.isNotEmpty 键（{property}=参数名）
  @ExceptionHandler(MissingServletRequestParameterException.class)
  public ResponseEntity<ObjectNode> handleMissingParam(MissingServletRequestParameterException e) {
    String msg = I18nMessages.t("validation.isNotEmpty", Map.of("property", e.getParameterName()));
    ApiException api = new ApiException(msg, 400, "VALIDATION_FAILED");
    return ResponseEntity.status(api.getHttpStatus()).body(flat.error(api.getErrCode(), api.getMessage(), api.getBizCode()));
  }

  // 解析校验文案（对齐 NestJS validationError）：DTO 显式 key 优先，其次约束名映射键，最后回退
  private String resolveValidationMsg(String raw, String constraintCode, Map<String, Object> args) {
    // ① DTO message 本身是 catalog key（t 命中则与原串不同）
    if (raw != null && !raw.isEmpty()) {
      String byKey = I18nMessages.t(raw, args);
      if (!byKey.equals(raw)) return byKey;
    }
    // ② 按约束名映射到统一的 validation.<约束> 键
    String vkey = constraintKey(constraintCode);
    if (vkey != null) {
      String byConstraint = I18nMessages.t(vkey, args);
      if (!byConstraint.equals(vkey)) return byConstraint;
    }
    // ③ 回退：原始 validator 文案 / 通用兜底
    return raw != null && !raw.isEmpty() ? raw : I18nMessages.t("common.validation_failed", args);
  }

  // Bean Validation 注解名 → NestJS class-validator 约束键名（跨后端统一同一套 validation.* 文案）
  private String constraintKey(String code) {
    if (code == null) return null;
    switch (code) {
      case "NotBlank":
      case "NotNull":
      case "NotEmpty":
        return "validation.isNotEmpty";
      case "Size":
      case "Length":
        return "validation.minLength";
      case "Pattern":
        return "validation.matches";
      case "Email":
        return "validation.isEmail";
      case "Min":
        return "validation.min";
      case "Max":
        return "validation.max";
      default:
        return null;
    }
  }

  // ClickHouse 不可用：映射为真实 HTTP 503 + body code=503（对齐 NestJS filter.ts ClickHouseUnavailableException → 503）
  // CH 弱依赖，前端按状态码识别"统计暂不可用"，不伪装成 200/空/0；非 500 不打堆栈（属预期降级）
  @ExceptionHandler(ClickHouseUnavailableException.class)
  public ResponseEntity<ObjectNode> handleClickHouseUnavailable(ClickHouseUnavailableException e) {
    return ResponseEntity.status(503).body(flat.error(503, e.getMessage()));
  }

  @ExceptionHandler(Exception.class)
  public ResponseEntity<ObjectNode> handleOther(Exception e) {
    log.error("[未捕获异常] {}", e.getMessage(), e);
    return ResponseEntity.ok(flat.error(500, e.getMessage() == null ? "服务器内部错误" : e.getMessage()));
  }
}
