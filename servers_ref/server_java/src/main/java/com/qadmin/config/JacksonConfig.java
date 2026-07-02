package com.qadmin.config;

import java.io.IOException;
import java.time.LocalDateTime;
import java.time.format.DateTimeFormatter;

import com.fasterxml.jackson.core.JsonGenerator;
import com.fasterxml.jackson.core.JsonParser;
import com.fasterxml.jackson.databind.DeserializationContext;
import com.fasterxml.jackson.databind.JsonDeserializer;
import com.fasterxml.jackson.databind.JsonSerializer;
import com.fasterxml.jackson.databind.SerializerProvider;
import com.fasterxml.jackson.databind.module.SimpleModule;
import org.springframework.boot.autoconfigure.jackson.Jackson2ObjectMapperBuilderCustomizer;
import org.springframework.context.annotation.Bean;
import org.springframework.context.annotation.Configuration;

// 时间序列化对齐 NestJS Date.toISOString()：UTC + 毫秒 + Z 后缀
// DB 存 UTC，实体用 LocalDateTime（UTC 墙钟），输出补 Z；前端 parseTime 剥 Z 当本地显示
@Configuration
public class JacksonConfig {

  // 输出：2026-06-14T03:00:00.000Z
  private static final DateTimeFormatter OUT = DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss.SSS'Z'");
  // 入参容错：同时接受 "yyyy-MM-dd HH:mm:ss" 与带 T/Z 的 ISO
  private static final DateTimeFormatter IN_SPACE = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss");

  @Bean
  public Jackson2ObjectMapperBuilderCustomizer qadminJacksonCustomizer() {
    return builder -> {
      SimpleModule module = new SimpleModule();
      module.addSerializer(LocalDateTime.class, new JsonSerializer<LocalDateTime>() {
        @Override
        public void serialize(LocalDateTime value, JsonGenerator gen, SerializerProvider sp) throws IOException {
          gen.writeString(OUT.format(value));
        }
      });
      module.addDeserializer(LocalDateTime.class, new JsonDeserializer<LocalDateTime>() {
        @Override
        public LocalDateTime deserialize(JsonParser p, DeserializationContext ctx) throws IOException {
          String text = p.getValueAsString();
          if (text == null || text.isEmpty()) return null;
          String t = text.trim();
          if (t.contains("T")) {
            // 去掉 Z / 毫秒，按 ISO 本地部分解析（UTC 墙钟）
            t = t.replace("Z", "");
            if (t.contains(".")) t = t.substring(0, t.indexOf('.'));
            return LocalDateTime.parse(t, DateTimeFormatter.ISO_LOCAL_DATE_TIME);
          }
          return LocalDateTime.parse(t, IN_SPACE);
        }
      });
      builder.modules(module);
    };
  }
}
