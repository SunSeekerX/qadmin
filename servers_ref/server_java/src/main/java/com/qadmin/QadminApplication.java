package com.qadmin;

import java.net.InetAddress;
import java.net.NetworkInterface;
import java.time.LocalDateTime;
import java.time.format.DateTimeFormatter;
import java.util.Enumeration;

import org.mybatis.spring.annotation.MapperScan;
import org.springframework.boot.ApplicationArguments;
import org.springframework.boot.ApplicationRunner;
import org.springframework.boot.SpringApplication;
import org.springframework.boot.autoconfigure.SpringBootApplication;
import org.springframework.scheduling.annotation.EnableScheduling;
import org.springframework.stereotype.Component;

import com.qadmin.common.TimeUtil;
import com.qadmin.config.AppProperties;

@SpringBootApplication
@EnableScheduling
@MapperScan("com.qadmin.**.mapper")
public class QadminApplication {

  public static void main(String[] args) {
    SpringApplication.run(QadminApplication.class, args);
  }

  @Component
  static class StartupBanner implements ApplicationRunner {

    private final AppProperties appProps;
    private final org.springframework.core.env.Environment env;

    StartupBanner(AppProperties appProps, org.springframework.core.env.Environment env) {
      this.appProps = appProps;
      this.env = env;
    }

    @Override
    public void run(ApplicationArguments args) {
      String appEnv = env.getProperty("spring.profiles.active", "development");
      String port = env.getProperty("server.port", "9411");
      String prefix = appProps.getApiPrefix();
      String localIp = getLocalIp();
      String bizTime = LocalDateTime.now(TimeUtil.BIZ_ZONE).format(DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss"));
      long pid = ProcessHandle.current().pid();

      System.out.println();
      System.out.printf("     \033[36m[PID %d] App running at:\033[0m%n", pid);
      System.out.printf("     - APP_ENV:  \033[32m%s\033[0m%n", appEnv);
      System.out.printf("     - Locale:   \033[32m%s\033[0m%n", LocalDateTime.now());
      System.out.printf("     - 业务时区: \033[33m%s\033[0m%n", bizTime);
      System.out.printf("     - Local:    \033[32mhttp://localhost:%s%s/\033[0m%n", port, prefix);
      System.out.printf("     - Network:  \033[32mhttp://%s:%s%s/\033[0m%n", localIp, port, prefix);
      System.out.println();
    }

    private static String getLocalIp() {
      try {
        Enumeration<NetworkInterface> interfaces = NetworkInterface.getNetworkInterfaces();
        while (interfaces.hasMoreElements()) {
          NetworkInterface ni = interfaces.nextElement();
          if (!ni.isUp() || ni.isLoopback()) continue;
          var addrs = ni.getInetAddresses();
          while (addrs.hasMoreElements()) {
            InetAddress addr = addrs.nextElement();
            if (addr.isLoopbackAddress() || addr.isLinkLocalAddress()) continue;
            if (addr instanceof java.net.Inet4Address) return addr.getHostAddress();
          }
        }
      } catch (Exception ignored) {}
      return "127.0.0.1";
    }
  }
}
