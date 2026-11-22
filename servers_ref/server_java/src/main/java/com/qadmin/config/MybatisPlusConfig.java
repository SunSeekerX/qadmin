package com.qadmin.config;

import java.time.LocalDateTime;
import java.util.Set;

import com.baomidou.mybatisplus.annotation.DbType;
import com.baomidou.mybatisplus.core.handlers.MetaObjectHandler;
import com.baomidou.mybatisplus.extension.plugins.MybatisPlusInterceptor;
import com.baomidou.mybatisplus.extension.plugins.handler.TenantLineHandler;
import com.baomidou.mybatisplus.extension.plugins.inner.PaginationInnerInterceptor;
import com.baomidou.mybatisplus.extension.plugins.inner.TenantLineInnerInterceptor;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.TenantContext;
import net.sf.jsqlparser.expression.Expression;
import net.sf.jsqlparser.expression.LongValue;
import org.apache.ibatis.reflection.MetaObject;
import org.springframework.context.annotation.Bean;
import org.springframework.context.annotation.Configuration;

@Configuration
public class MybatisPlusConfig {

  // 仅这些表带 tenant_id（init.sql 含 tenant_id 列），其余表一律不加租户过滤
  // 表名必须与 @TableName 实际值（sys_ 前缀）逐字一致，否则 ignoreTable 匹配不上、租户过滤失效
  private static final Set<String> TENANT_TABLES = Set.of("sys_user", "sys_role", "sys_dept", "sys_post", "sys_notice",
      "biz_proxy", "biz_proxy_group", "biz_proxy_group_rel", "biz_proxy_config");
  private static final Set<String> PROXY_TENANT_TABLES = Set.of("biz_proxy", "biz_proxy_group", "biz_proxy_group_rel", "biz_proxy_config");

  private final AppProperties props;

  public MybatisPlusConfig(AppProperties props) {
    this.props = props;
  }

  @Bean
  public MybatisPlusInterceptor mybatisPlusInterceptor() {
    MybatisPlusInterceptor interceptor = new MybatisPlusInterceptor();

    // 1) 多租户（必须在分页之前）
    interceptor.addInnerInterceptor(new TenantLineInnerInterceptor(new TenantLineHandler() {
      @Override
      public Expression getTenantId() {
        Integer tid = TenantContext.get();
        return new LongValue(tid == null ? 0L : tid.longValue());
      }

      @Override
      public String getTenantIdColumn() {
        return "tenant_id";
      }

      @Override
      public boolean ignoreTable(String tableName) {
        String table = tableName.toLowerCase().replace("`", "");
        // 总开关关闭 / 显式忽略（平台超管系统级操作）/ 非租户表 → 不加过滤
        if (!props.isTenantEnable()) return true;
        // 平台用户的旧版系统表豁免不扩展到代理池；跨租户后台任务需无登录上下文且显式 ignore。
        boolean proxyTable = PROXY_TENANT_TABLES.contains(table);
        if (TenantContext.isIgnore() && !(proxyTable && AuthHolder.get() != null)) return true;
        return !TENANT_TABLES.contains(table);
      }
    }));

    // 2) 分页
    interceptor.addInnerInterceptor(new PaginationInnerInterceptor(DbType.MYSQL));
    // 无乐观锁：NestJS 已移除 version 列，init.sql 无此列
    return interceptor;
  }

  // 审计字段自动填充（代码显式控制时间，对齐"禁止 repo.save 隐式时间"）
  @Bean
  public MetaObjectHandler metaObjectHandler() {
    return new MetaObjectHandler() {
      @Override
      public void insertFill(MetaObject mo) {
        LocalDateTime now = LocalDateTime.now(java.time.ZoneOffset.UTC);
        strictInsertFill(mo, "createTime", LocalDateTime.class, now);
        strictInsertFill(mo, "updateTime", LocalDateTime.class, now);
        strictInsertFill(mo, "createBy", String.class, AuthHolder.userName());
        strictInsertFill(mo, "updateBy", String.class, AuthHolder.userName());
      }

      @Override
      public void updateFill(MetaObject mo) {
        strictUpdateFill(mo, "updateTime", LocalDateTime.class, LocalDateTime.now(java.time.ZoneOffset.UTC));
        strictUpdateFill(mo, "updateBy", String.class, AuthHolder.userName());
      }
    };
  }
}
