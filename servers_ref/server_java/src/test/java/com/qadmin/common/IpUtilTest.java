package com.qadmin.common;

import static org.junit.jupiter.api.Assertions.*;
import static org.mockito.ArgumentMatchers.*;
import static org.mockito.Mockito.*;

import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.Charset;
import java.time.Duration;

import org.junit.jupiter.api.Test;
import org.mockito.ArgumentCaptor;
import org.mockito.MockedStatic;

class IpUtilTest {
  // 在 IpUtil 初始化时替换 JDK 工厂；本测试始终不建立网络连接。
  @Test void locationRequiresAnOptInAndPublicLiteralAndUsesHttpsWithoutRedirects() throws Exception {
    HttpClient client = mock(HttpClient.class);
    HttpClient.Builder builder = mock(HttpClient.Builder.class, RETURNS_SELF);
    when(builder.build()).thenReturn(client);
    try (MockedStatic<HttpClient> factory = mockStatic(HttpClient.class)) {
      factory.when(HttpClient::newBuilder).thenReturn(builder);
      assertEquals("未知", IpUtil.getLocation("8.8.8.8", false));
      for (String invalid : new String[] {"", "localhost", "example.invalid", "127.1", "01.2.3.4", "256.1.1.1", "fe80::1%eth0", "[::1]"})
        assertEquals("未知", IpUtil.getLocation(invalid, true), invalid);
      for (String privateIp : new String[] {"127.0.0.1", "10.2.3.4", "100.64.0.1", "192.168.1.1", "198.18.0.1", "192.0.2.1", "224.1.1.1", "::", "::1", "fc00::1", "fe80::1", "fec0::1", "ff02::1", "2001:db8::1", "::ffff:127.0.0.1"})
        assertEquals("内网IP", IpUtil.getLocation(privateIp, true), privateIp);
      verifyNoInteractions(client);
      verify(builder).connectTimeout(Duration.ofSeconds(3));
      verify(builder).followRedirects(HttpClient.Redirect.NEVER);

      @SuppressWarnings("unchecked") HttpResponse<byte[]> response = mock(HttpResponse.class);
      when(response.statusCode()).thenReturn(200);
      when(response.body()).thenReturn("{\"pro\":\"测试省\",\"city\":\"测试市\"}".getBytes(Charset.forName("GBK")));
      when(client.send(any(HttpRequest.class), org.mockito.ArgumentMatchers.<HttpResponse.BodyHandler<byte[]>>any())).thenReturn(response);
      assertEquals("测试省 测试市", IpUtil.getLocation("8.8.8.8", true));
      ArgumentCaptor<HttpRequest> request = ArgumentCaptor.forClass(HttpRequest.class);
      verify(client).send(request.capture(), org.mockito.ArgumentMatchers.<HttpResponse.BodyHandler<byte[]>>any());
      assertEquals("https", request.getValue().uri().getScheme());
      assertEquals("whois.pconline.com.cn", request.getValue().uri().getHost());
      assertEquals("ip=8.8.8.8&json=true", request.getValue().uri().getRawQuery());
      assertEquals(Duration.ofSeconds(3), request.getValue().timeout().orElseThrow());
      when(response.statusCode()).thenReturn(302);
      assertEquals("未知", IpUtil.getLocation("8.8.4.4", true));
      verify(response, times(1)).body();
    }
  }
}
