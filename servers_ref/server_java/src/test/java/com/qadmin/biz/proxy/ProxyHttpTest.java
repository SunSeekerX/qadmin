package com.qadmin.biz.proxy;

import static org.junit.jupiter.api.Assertions.*;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.Authenticator;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.PasswordAuthentication;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Base64;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

import org.junit.jupiter.api.Test;

class ProxyHttpTest {
  private static final String USER_A = "tenant+a", USER_B = "tenant-b";
  private static final String PASS_A = "a:secret", PASS_B = "b-secret";

  @Test void httpCredentialsStayOnTheirConnectionAndDoNotBorrowTheDefault() throws Exception {
    Authenticator original = Authenticator.getDefault();
    AtomicInteger defaultCalls = new AtomicInteger();
    Authenticator sentinel = sentinel(defaultCalls);
    Authenticator.setDefault(sentinel);
    try (Loopback server = new Loopback(socket -> {
      String request = headers(socket.getInputStream());
      String user = null;
      for (String line : request.split("\r\n")) {
        if (!line.toLowerCase(java.util.Locale.ROOT).startsWith("proxy-authorization:")) continue;
        String auth = line.substring(line.indexOf(':') + 1).trim();
        if (auth.equals(basic(USER_A, PASS_A))) user = USER_A;
        if (auth.equals(basic(USER_B, PASS_B))) user = USER_B;
      }
      if (user == null) reply(socket, 407, "Proxy-Authenticate: Basic realm=\"fixture\"\r\n", "");
      else reply(socket, 200, "", user);
    })) {
      parallelCredentials("http", server.port(), USER_A, USER_B);
      assertEquals(407, request("http://127.0.0.1:" + server.port(), "http://origin.invalid/no-auth", 1000).status());
      assertSame(sentinel, Authenticator.getDefault());
      assertEquals(0, defaultCalls.get());
      server.assertHealthy();
    } finally { Authenticator.setDefault(original); }
  }

  @Test void socksCredentialsAreIsolatedAndFragmentedRepliesAreReassembled() throws Exception {
    Authenticator original = Authenticator.getDefault();
    AtomicInteger defaultCalls = new AtomicInteger();
    Authenticator sentinel = sentinel(defaultCalls);
    Authenticator.setDefault(sentinel);
    try (Loopback server = socks(false, false, new ConcurrentLinkedQueue<>())) {
      parallelCredentials("socks5", server.port(), USER_A + "|origin.invalid:80", USER_B + "|origin.invalid:80");
      assertEquals("anonymous|origin.invalid:80",
          request("socks5://127.0.0.1:" + server.port(), "http://origin.invalid/no-auth", 1000).body());
      assertSame(sentinel, Authenticator.getDefault());
      assertEquals(0, defaultCalls.get());
      server.assertHealthy();
    } finally { Authenticator.setDefault(original); }
  }

  @Test void socksRejectsBadOrMissingCredentials() throws Exception {
    try (Loopback server = socks(true, false, new ConcurrentLinkedQueue<>())) {
      assertThrows(IOException.class, () -> request("socks5://wrong:wrong@127.0.0.1:" + server.port(), "http://origin.invalid/", 1000));
      assertThrows(IOException.class, () -> request("socks5://127.0.0.1:" + server.port(), "http://origin.invalid/", 1000));
      server.assertHealthy();
    }
  }

  @Test void socksHandshakeHasOneBoundedDeadline() throws Exception {
    try (Loopback server = socks(false, true, new ConcurrentLinkedQueue<>())) {
      long start = System.nanoTime();
      assertThrows(IOException.class, () -> request("socks5://127.0.0.1:" + server.port(), "http://origin.invalid/", 180));
      assertTrue(TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - start) < 1500, "handshake timeout must be bounded");
      server.assertHealthy();
    }
  }

  @Test void socksRedirectReconnectsToTheNewTargetThroughTheSameProxy() throws Exception {
    ConcurrentLinkedQueue<String> destinations = new ConcurrentLinkedQueue<>();
    try (Loopback server = socks(false, false, destinations)) {
      String proxy = "socks5://tenant%2Ba:a%3Asecret@127.0.0.1:" + server.port();
      Result result = request(proxy, "http://origin.invalid/redirect", 1000);
      assertEquals(200, result.status());
      assertEquals(USER_A + "|redirected.invalid:8081", result.body());
      assertEquals(List.of("origin.invalid:80", "redirected.invalid:8081"), new ArrayList<>(destinations));
      server.assertHealthy();
    }
  }

  private static void parallelCredentials(String scheme, int port, String expectedA, String expectedB) throws Exception {
    try (ExecutorService executor = Executors.newVirtualThreadPerTaskExecutor()) {
      List<Future<String>> responses = new ArrayList<>();
      for (int i = 0; i < 16; i++) {
        boolean first = i % 2 == 0;
        String info = first ? "tenant%2Ba:a%3Asecret" : "tenant-b:b-secret";
        responses.add(executor.submit(() -> request(scheme + "://" + info + "@127.0.0.1:" + port,
            "http://origin.invalid/parallel", 3000).body()));
      }
      for (int i = 0; i < responses.size(); i++)
        assertEquals(i % 2 == 0 ? expectedA : expectedB, responses.get(i).get(10, TimeUnit.SECONDS));
    }
  }

  private static Authenticator sentinel(AtomicInteger calls) {
    return new Authenticator() {
      @Override protected PasswordAuthentication getPasswordAuthentication() {
        calls.incrementAndGet();
        return new PasswordAuthentication("global-secret", "must-not-be-used".toCharArray());
      }
    };
  }

  private record Result(int status, String body) {}

  private static Result request(String proxy, String target, int timeout) throws IOException {
    HttpURLConnection connection = ProxyHttp.open(proxy, target);
    try {
      connection.setConnectTimeout(timeout);
      connection.setReadTimeout(timeout);
      int status = connection.getResponseCode();
      if (status >= 400) return new Result(status, "");
      try (InputStream body = connection.getInputStream()) {
        return new Result(status, new String(body.readAllBytes(), StandardCharsets.UTF_8));
      }
    } finally { connection.disconnect(); }
  }

  private static Loopback socks(boolean requireAuth, boolean stall, ConcurrentLinkedQueue<String> destinations) throws IOException {
    return new Loopback(socket -> {
      InputStream input = socket.getInputStream();
      assertEquals(5, input.read());
      byte[] methods = exact(input, input.read());
      if (stall) { Thread.sleep(600); return; }
      boolean offeredAuth = false;
      for (byte method : methods) if (method == 2) offeredAuth = true;
      boolean authenticate = offeredAuth || requireAuth;
      fragmented(socket, new byte[] {5, (byte) (authenticate ? 2 : 0)});
      if (requireAuth && !offeredAuth) return;
      String user = "anonymous";
      if (authenticate) {
        assertEquals(1, input.read());
        user = new String(exact(input, input.read()), StandardCharsets.UTF_8);
        String password = new String(exact(input, input.read()), StandardCharsets.UTF_8);
        boolean valid = (USER_A.equals(user) && PASS_A.equals(password)) || (USER_B.equals(user) && PASS_B.equals(password));
        fragmented(socket, new byte[] {1, (byte) (valid ? 0 : 1)});
        if (!valid) return;
      }
      assertArrayEquals(new byte[] {5, 1, 0}, exact(input, 3));
      int type = input.read();
      String host = switch (type) {
        case 1 -> InetAddress.getByAddress(exact(input, 4)).getHostAddress();
        case 4 -> InetAddress.getByAddress(exact(input, 16)).getHostAddress();
        case 3 -> new String(exact(input, input.read()), StandardCharsets.US_ASCII);
        default -> throw new IOException("unexpected address type " + type);
      };
      byte[] portBytes = exact(input, 2);
      String destination = host + ":" + (Byte.toUnsignedInt(portBytes[0]) * 256 + Byte.toUnsignedInt(portBytes[1]));
      destinations.add(destination);
      fragmented(socket, new byte[] {5, 0, 0, 1, 127, 0, 0, 1, 0, 1});
      String request = headers(input);
      if (request.startsWith("GET /redirect ")) reply(socket, 302, "Location: http://redirected.invalid:8081/done\r\n", "");
      else reply(socket, 200, "", user + "|" + destination);
    });
  }

  private static String basic(String user, String pass) {
    return "Basic " + Base64.getEncoder().encodeToString((user + ":" + pass).getBytes(StandardCharsets.ISO_8859_1));
  }

  private static byte[] exact(InputStream input, int count) throws IOException {
    if (count < 0) throw new IOException("peer closed");
    byte[] bytes = input.readNBytes(count);
    if (bytes.length != count) throw new IOException("peer closed");
    return bytes;
  }

  private static String headers(InputStream input) throws IOException {
    ByteArrayOutputStream bytes = new ByteArrayOutputStream();
    while (bytes.size() < 16_384) {
      int next = input.read();
      if (next < 0) throw new IOException("peer closed before headers");
      bytes.write(next);
      String text = bytes.toString(StandardCharsets.ISO_8859_1);
      if (text.endsWith("\r\n\r\n")) return text;
    }
    throw new IOException("headers too large");
  }

  private static void fragmented(Socket socket, byte[] bytes) throws Exception {
    for (byte value : bytes) {
      socket.getOutputStream().write(value);
      socket.getOutputStream().flush();
      Thread.sleep(1);
    }
  }

  private static void reply(Socket socket, int status, String extraHeaders, String body) throws IOException {
    byte[] bytes = body.getBytes(StandardCharsets.UTF_8);
    socket.getOutputStream().write(("HTTP/1.1 " + status + " Fixture\r\n" + extraHeaders
        + "Connection: close\r\nContent-Length: " + bytes.length + "\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
    socket.getOutputStream().write(bytes);
    socket.getOutputStream().flush();
  }

  @FunctionalInterface private interface Handler { void handle(Socket socket) throws Exception; }

  private static final class Loopback implements AutoCloseable {
    private final ServerSocket server = new ServerSocket(0, 50, InetAddress.getByName("127.0.0.1"));
    private final ExecutorService executor = Executors.newVirtualThreadPerTaskExecutor();
    private final Set<Socket> clients = ConcurrentHashMap.newKeySet();
    private final ConcurrentLinkedQueue<Throwable> failures = new ConcurrentLinkedQueue<>();
    private volatile boolean closing;

    Loopback(Handler handler) throws IOException {
      executor.submit(() -> {
        while (!closing) {
          try {
            Socket client = server.accept();
            clients.add(client);
            executor.submit(() -> {
              try (client) { client.setSoTimeout(5000); handler.handle(client); }
              catch (Throwable error) { if (!closing) failures.add(error); }
              finally { clients.remove(client); }
            });
          } catch (IOException error) { if (!closing) failures.add(error); }
        }
      });
    }

    int port() { return server.getLocalPort(); }
    void assertHealthy() { assertTrue(failures.isEmpty(), () -> "fixture failure: " + failures); }
    @Override public void close() throws Exception {
      closing = true;
      server.close();
      for (Socket client : clients) client.close();
      executor.shutdownNow();
      assertTrue(executor.awaitTermination(2, TimeUnit.SECONDS), "loopback fixture leaked tasks");
    }
  }
}
