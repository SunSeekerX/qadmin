package com.qadmin;

import org.mybatis.spring.annotation.MapperScan;
import org.springframework.boot.SpringApplication;
import org.springframework.boot.autoconfigure.SpringBootApplication;
import org.springframework.scheduling.annotation.EnableScheduling;

// qadmin 第四套同构后端：Spring Boot 3 + MyBatis-Plus，全量对齐 NestJS，作为 worker 与三端共库共跑
@SpringBootApplication
@EnableScheduling
@MapperScan("com.qadmin.**.mapper")
public class QadminApplication {

  public static void main(String[] args) {
    SpringApplication.run(QadminApplication.class, args);
  }
}
