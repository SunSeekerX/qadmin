package com.qadmin.biz.proxy;

import java.io.IOException;
import java.io.InputStream;
import java.net.Authenticator;
import java.net.HttpURLConnection;
import java.net.IDN;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.PasswordAuthentication;
import java.net.Proxy;
import java.net.Socket;
import java.net.SocketAddress;
import java.net.SocketTimeoutException;
import java.net.URI;
import java.net.URL;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.atomic.AtomicReference;

import org.apache.hc.client5.http.DnsResolver;
import org.apache.hc.client5.http.SchemePortResolver;
import org.apache.hc.client5.http.classic.methods.HttpUriRequestBase;
import org.apache.hc.client5.http.config.ConnectionConfig;
import org.apache.hc.client5.http.config.RequestConfig;
import org.apache.hc.client5.http.impl.classic.CloseableHttpClient;
import org.apache.hc.client5.http.impl.classic.CloseableHttpResponse;
import org.apache.hc.client5.http.impl.classic.HttpClients;
import org.apache.hc.client5.http.impl.io.DefaultHttpClientConnectionOperator;
import org.apache.hc.client5.http.impl.io.PoolingHttpClientConnectionManagerBuilder;
import org.apache.hc.client5.http.io.HttpClientConnectionOperator;
import org.apache.hc.client5.http.io.ManagedHttpClientConnection;
import org.apache.hc.client5.http.ssl.TlsSocketStrategy;
import org.apache.hc.core5.http.config.RegistryBuilder;
import org.apache.hc.core5.http.HttpHost;
import org.apache.hc.core5.http.io.SocketConfig;
import org.apache.hc.core5.http.protocol.HttpContext;
import org.apache.hc.core5.net.NamedEndpoint;
import org.apache.hc.core5.util.Timeout;

// 管理端探测传输：认证信息只属于当前连接；不使用进程全局认证或全局连接池。
final class ProxyHttp {
  private ProxyHttp() {}

  static HttpURLConnection open(String proxyUrl, String targetUrl) throws IOException {
    URI proxy = URI.create(proxyUrl);
    URL target = URI.create(targetUrl).toURL();
    if (proxy.getScheme().toLowerCase(java.util.Locale.ROOT).startsWith("socks")) {
      return new SocksConnection(proxy, target);
    }
    HttpURLConnection connection = (HttpURLConnection) target.openConnection(
        new Proxy(Proxy.Type.HTTP, new InetSocketAddress(proxy.getHost(), proxy.getPort())));
    String[] credentials = credentials(proxy);
    // 无凭据代理也绑定独立认证器，避免回退读取其他模块设置的默认凭据。
    connection.setAuthenticator(new Authenticator() {
      @Override protected PasswordAuthentication getPasswordAuthentication() {
        if (credentials == null || getRequestorType() != RequestorType.PROXY
            || !proxy.getHost().equalsIgnoreCase(getRequestingHost()) || proxy.getPort() != getRequestingPort()) return null;
        return new PasswordAuthentication(credentials[0], credentials[1].toCharArray());
      }
    });
    return connection;
  }

  private static String[] credentials(URI proxy) {
    if (proxy.getRawUserInfo() == null) return null;
    String[] parts = proxy.getRawUserInfo().split(":", 2);
    return new String[] { decode(parts[0]), parts.length == 2 ? decode(parts[1]) : "" };
  }

  private static String decode(String value) {
    return URLDecoder.decode(value.replace("+", "%2B"), StandardCharsets.UTF_8);
  }

  // 仅适配现有探测用到的无请求体 HTTP 方法，响应体仍流式读取。
  private static final class SocksConnection extends HttpURLConnection {
    private final URI proxy;
    private CloseableHttpClient client;
    private CloseableHttpResponse response;

    SocksConnection(URI proxy, URL target) { super(target); this.proxy = proxy; }

    @Override public void connect() throws IOException {
      if (connected) return;
      PoolingHttpClientConnectionManagerBuilder manager = new PoolingHttpClientConnectionManagerBuilder() {
        @Override protected HttpClientConnectionOperator createConnectionOperator(
            SchemePortResolver ports, DnsResolver dns, TlsSocketStrategy tls) {
          AtomicReference<InetSocketAddress> destination = new AtomicReference<>();
          return new DefaultHttpClientConnectionOperator(ignored -> {
            InetSocketAddress target = destination.get();
            return new SocksSocket(proxy, target.getHostString(), target.getPort());
          }, ports, dns, RegistryBuilder.<TlsSocketStrategy>create().register("https", tls).build()) {
            @Override public void connect(ManagedHttpClientConnection connection, HttpHost host,
                NamedEndpoint endpoint, InetSocketAddress local, Timeout timeout, SocketConfig socketConfig,
                Object attachment, HttpContext context) throws IOException {
              int port = host.getPort() > 0 ? host.getPort() : ("https".equals(host.getSchemeName()) ? 443 : 80);
              destination.set(InetSocketAddress.createUnresolved(host.getHostName(), port));
              super.connect(connection, host, endpoint, local, timeout, socketConfig, attachment, context);
            }
          };
        }
      };
      // 目标名由 SOCKS 服务端解析；占位地址仅供 HTTP 连接编排使用，绝不直连。
      manager.setDnsResolver(new DnsResolver() {
        @Override public InetAddress[] resolve(String host) { return new InetAddress[] { InetAddress.getLoopbackAddress() }; }
        @Override public String resolveCanonicalHostname(String host) { return host; }
      });
      manager.setDefaultConnectionConfig(ConnectionConfig.custom()
          .setConnectTimeout(Timeout.ofMilliseconds(getConnectTimeout()))
          .setSocketTimeout(Timeout.ofMilliseconds(getReadTimeout())).build());
      client = HttpClients.custom().setConnectionManager(manager.build())
          .disableAutomaticRetries().disableCookieManagement()
          .setDefaultRequestConfig(RequestConfig.custom().setRedirectsEnabled(getInstanceFollowRedirects())
              .setResponseTimeout(Timeout.ofMilliseconds(getReadTimeout())).build()).build();
      try {
        // 此连接携带代理凭据，重定向仍必须留在同一代理隧道。
        response = client.execute(new HttpUriRequestBase(method, URI.create(url.toString())));
        responseCode = response.getCode();
        connected = true;
      } catch (IOException | RuntimeException e) {
        disconnect();
        throw e;
      }
    }

    @Override public int getResponseCode() throws IOException { connect(); return responseCode; }
    @Override public InputStream getInputStream() throws IOException {
      connect();
      if (responseCode >= 400) throw new IOException("HTTP status " + responseCode);
      return response.getEntity() == null ? InputStream.nullInputStream() : response.getEntity().getContent();
    }
    @Override public InputStream getErrorStream() {
      if (response == null || responseCode < 400 || response.getEntity() == null) return null;
      try { return response.getEntity().getContent(); } catch (IOException e) { return null; }
    }
    @Override public boolean usingProxy() { return true; }
    @Override public void disconnect() {
      try { if (response != null) response.close(); }
      catch (IOException ignored) {}
      finally {
        try { if (client != null) client.close(); } catch (IOException ignored) {}
        response = null;
        client = null;
        connected = false;
      }
    }
  }

  // RFC 1928/1929：凭据直接写入该隧道，不经过 JVM 默认认证器。
  // socks5+tls 沿用参考端原有的普通 SOCKS5 能力，不声称提供 ClientHello 指纹模拟。
  private static final class SocksSocket extends Socket {
    private final URI proxy;
    private final String targetHost;
    private final int targetPort;

    SocksSocket(URI proxy, String targetHost, int targetPort) {
      super(Proxy.NO_PROXY);
      this.proxy = proxy;
      this.targetHost = targetHost;
      this.targetPort = targetPort;
    }

    @Override public void connect(SocketAddress ignored, int timeout) throws IOException {
      long deadline = timeout > 0 ? System.nanoTime() + timeout * 1_000_000L : Long.MAX_VALUE;
      int readTimeout = getSoTimeout();
      try {
        super.connect(new InetSocketAddress(proxy.getHost(), proxy.getPort()), timeout);
        String[] auth = credentials(proxy);
        getOutputStream().write(auth == null ? new byte[] {5, 1, 0} : new byte[] {5, 2, 0, 2});
        byte[] method = readExact(2, deadline);
        if (method[0] != 5 || (method[1] != 0 && method[1] != 2)) throw new IOException("SOCKS5 authentication method rejected");
        if (method[1] == 2) {
          if (auth == null) throw new IOException("SOCKS5 credentials required");
          byte[] user = auth[0].getBytes(StandardCharsets.UTF_8), pass = auth[1].getBytes(StandardCharsets.UTF_8);
          if (user.length == 0 || user.length > 255 || pass.length > 255) throw new IOException("SOCKS5 credentials length invalid");
          getOutputStream().write(1);
          getOutputStream().write(user.length);
          getOutputStream().write(user);
          getOutputStream().write(pass.length);
          getOutputStream().write(pass);
          byte[] result = readExact(2, deadline);
          if (result[0] != 1 || result[1] != 0) throw new IOException("SOCKS5 authentication failed");
        }
        getOutputStream().write(new byte[] {5, 1, 0});
        String host = targetHost.replace("[", "").replace("]", "");
        if (host.contains(":") || host.matches("[0-9]+(?:\\.[0-9]+){3}")) {
          byte[] address = InetAddress.getByName(host).getAddress();
          getOutputStream().write(address.length == 4 ? 1 : 4);
          getOutputStream().write(address);
        } else {
          byte[] address = IDN.toASCII(host).getBytes(StandardCharsets.US_ASCII);
          if (address.length == 0 || address.length > 255) throw new IOException("SOCKS5 target name invalid");
          getOutputStream().write(3);
          getOutputStream().write(address.length);
          getOutputStream().write(address);
        }
        getOutputStream().write(new byte[] {(byte) (targetPort >> 8), (byte) targetPort});
        byte[] reply = readExact(4, deadline);
        if (reply[0] != 5 || reply[1] != 0 || reply[2] != 0) throw new IOException("SOCKS5 connect rejected");
        int addressSize = switch (reply[3]) {
          case 1 -> 4;
          case 4 -> 16;
          case 3 -> Byte.toUnsignedInt(readExact(1, deadline)[0]);
          default -> throw new IOException("SOCKS5 address type invalid");
        };
        readExact(addressSize + 2, deadline);
        setSoTimeout(readTimeout);
      } catch (IOException | RuntimeException e) {
        try { close(); } catch (IOException closeError) { e.addSuppressed(closeError); }
        throw e;
      }
    }

    private byte[] readExact(int size, long deadline) throws IOException {
      byte[] result = new byte[size];
      int offset = 0;
      while (offset < size) {
        if (deadline != Long.MAX_VALUE) {
          long remainingMs = (deadline - System.nanoTime()) / 1_000_000L;
          if (remainingMs <= 0) throw new SocketTimeoutException("SOCKS5 handshake timed out");
          setSoTimeout((int) Math.min(remainingMs, Integer.MAX_VALUE));
        }
        int read = getInputStream().read(result, offset, size - offset);
        if (read < 0) throw new IOException("SOCKS5 peer closed during handshake");
        offset += read;
      }
      return result;
    }
  }
}
