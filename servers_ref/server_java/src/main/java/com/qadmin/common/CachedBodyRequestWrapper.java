package com.qadmin.common;

import jakarta.servlet.ReadListener;
import jakarta.servlet.ServletInputStream;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletRequestWrapper;

import java.io.ByteArrayInputStream;
import java.io.IOException;

// 预读整个请求体到字节数组、支持多次读取的请求包装（供 RepeatSubmitInterceptor 在 preHandle 读 body 参与防重标识，
// 同时不消费掉 controller 绑定用的 body）。ContentCachingRequestWrapper 只在 body 被读后才缓存、preHandle 阶段拿不到，故自实现。
public class CachedBodyRequestWrapper extends HttpServletRequestWrapper {

  private final byte[] body;

  public CachedBodyRequestWrapper(HttpServletRequest request) throws IOException {
    super(request);
    this.body = request.getInputStream().readAllBytes();
  }

  public byte[] getCachedBody() { return body; }

  @Override
  public ServletInputStream getInputStream() {
    ByteArrayInputStream bais = new ByteArrayInputStream(body);
    return new ServletInputStream() {
      @Override public boolean isFinished() { return bais.available() == 0; }
      @Override public boolean isReady() { return true; }
      @Override public void setReadListener(ReadListener l) {}
      @Override public int read() { return bais.read(); }
    };
  }

  @Override
  public java.io.BufferedReader getReader() {
    return new java.io.BufferedReader(new java.io.InputStreamReader(getInputStream()));
  }
}
