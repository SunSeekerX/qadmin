package com.qadmin.common;

import jakarta.servlet.FilterChain;
import jakarta.servlet.ServletException;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.core.annotation.Order;
import org.springframework.stereotype.Component;
import org.springframework.web.filter.OncePerRequestFilter;

import java.io.IOException;

// 缓存请求体，使 RepeatSubmitInterceptor 能读 body 参与防重标识（对齐 NestJS RepeatSubmitGuard 比对 body），
// 且不消费掉 controller 的 body。放在最前（Order 最小）。仅包装 application/json（文件上传/表单不缓存，避免大文件驻内存）。
@Component
@Order(Integer.MIN_VALUE)
public class ContentCachingFilter extends OncePerRequestFilter {

  @Override
  protected void doFilterInternal(HttpServletRequest request, HttpServletResponse response, FilterChain chain)
      throws ServletException, IOException {
    String ct = request.getContentType();
    String base = ct == null ? "" : ct.split(";")[0].trim().toLowerCase();
    if ("application/json".equals(base)) {
      chain.doFilter(new CachedBodyRequestWrapper(request), response);
    } else {
      chain.doFilter(request, response);
    }
  }
}
