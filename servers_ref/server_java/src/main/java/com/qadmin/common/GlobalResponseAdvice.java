package com.qadmin.common;

import com.fasterxml.jackson.databind.node.ObjectNode;
import org.springframework.core.MethodParameter;
import org.springframework.http.MediaType;
import org.springframework.http.server.ServerHttpRequest;
import org.springframework.http.server.ServerHttpResponse;
import org.springframework.http.converter.HttpMessageConverter;
import org.springframework.http.converter.json.MappingJackson2HttpMessageConverter;
import org.springframework.web.bind.annotation.RestControllerAdvice;
import org.springframework.web.servlet.mvc.method.annotation.ResponseBodyAdvice;

// 统一把 controller 返回值包成 NestJS 扁平包络 {code,msg,...}（对齐 ReponseTransformInterceptor）
// @Keep 与二进制流（非 JSON converter）跳过；已是带 code 的 ObjectNode（健康检查/异常）不二次包装
@RestControllerAdvice
public class GlobalResponseAdvice implements ResponseBodyAdvice<Object> {

  private final FlatResponse flat;

  public GlobalResponseAdvice(FlatResponse flat) {
    this.flat = flat;
  }

  @Override
  public boolean supports(MethodParameter returnType, Class<? extends HttpMessageConverter<?>> converterType) {
    if (returnType.hasMethodAnnotation(Keep.class)) return false;
    if (returnType.getContainingClass().isAnnotationPresent(Keep.class)) return false;
    // 仅包装走 Jackson 的 JSON 响应；二进制/字符串 converter 不动
    return MappingJackson2HttpMessageConverter.class.isAssignableFrom(converterType);
  }

  @Override
  public Object beforeBodyWrite(Object body, MethodParameter returnType, MediaType selectedContentType,
                                Class<? extends HttpMessageConverter<?>> selectedConverterType,
                                ServerHttpRequest request, ServerHttpResponse response) {
    // 已构造好的 {code,...}（异常处理器/健康检查）直接透传，避免双重包装
    if (body instanceof ObjectNode node && node.has("code")) {
      return body;
    }
    // DataObj.create(x) 解包为其内层值再交给 flat 统一包一层 data，避免 {data:{data:x}} 双重嵌套
    if (body instanceof DataObj<?> dataObj) {
      return flat.ok(dataObj.getData());
    }
    return flat.ok(body);
  }
}
