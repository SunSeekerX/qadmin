package com.qadmin.common;

import java.util.regex.Pattern;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.modules.system.role.entity.Role;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Component;

// 数据权限助手（对齐 NestJS interceptors.ts DataScopeInterceptor.setDataScope）
// 按当前 LoginUser 的角色 dataScope 生成 SQL 片段，供 service 用 QueryWrapper.apply(sql) 注入
// dataScope：1=全部 / 2=自定义(sys_role_dept) / 3=本部门 / 4=本部门及下(mpath) / 5=仅本人
// admin/超管放行返回空串（无限制）；非 admin 无规则 fail-closed 仅本人
// 角色与部门权威读 Redis adminRoles(uid)/adminDeptId(uid)，与 NestJS 同源（含 roleId/roleKey/dataScope）
@Component
public class DataScopeHelper {

  private static final Logger log = LoggerFactory.getLogger(DataScopeHelper.class);
  private final RedisService redis;
  private final ObjectMapper mapper;

  // 列名/别名白名单（防 SQL 注入）：字母开头，仅字母数字下划线点
  private static final Pattern COLUMN = Pattern.compile("^[a-zA-Z][a-zA-Z0-9_.]*$");

  public DataScopeHelper(RedisService redis, ObjectMapper mapper) {
    this.redis = redis;
    this.mapper = mapper;
  }

  // 生成数据权限 SQL 片段（带括号），无限制返回空串
  // deptColumn 形如 "u.dept_id"，createByColumn 形如 "u.user_id"（已含表别名，由调用方按自身查询拼）
  public String buildDeptScopeSql(LoginUser user, String deptColumn, String createByColumn) {
    if (user == null || user.getUserId() == null) {
      // 无登录态 fail-closed：不返任何数据（恒假条件）
      return "( 1 = 0 )";
    }
    // 列名白名单校验（防注入）
    if (!COLUMN.matcher(deptColumn).matches() || !COLUMN.matcher(createByColumn).matches()) {
      throw new ApiException("非法的数据权限列名");
    }

    int userId = user.getUserId();

    // 超管放行（admin 角色或 *:*:* 权限）：无限制
    if (user.isSuperAdmin()) return "";

    // 读完整角色对象（含 dataScope），权威同 NestJS adminRoles
    Role[] roles = readRoles(userId);
    // admin 角色二次放行（与 Redis 角色对象口径一致）
    if (roles != null) {
      for (Role role : roles) {
        if ("admin".equals(role.getRoleKey())) return "";
      }
    }

    Integer deptId = readDeptId(userId);
    boolean hasDept = deptId != null;

    StringBuilder sb = new StringBuilder();
    if (roles != null) {
      for (Role role : roles) {
        String dataScope = role.getDataScope();
        if ("1".equals(dataScope)) {
          // 全部数据权限：无限制，直接返回空串
          return "";
        } else if ("2".equals(dataScope)) {
          // 自定义数据权限：本角色被授权的部门集合
          sb.append(" OR ").append(deptColumn)
            .append(" IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = ").append(role.getRoleId()).append(" )");
        } else if ("3".equals(dataScope)) {
          // 本部门数据权限（无部门用户降级仅本人）
          if (hasDept) sb.append(" OR ").append(deptColumn).append(" = ").append(deptId);
          else sb.append(" OR ").append(createByColumn).append(" = ").append(userId);
        } else if ("4".equals(dataScope)) {
          // 本部门及以下（mpath 物化路径，无部门用户降级仅本人）
          if (hasDept) sb.append(" OR ").append(deptColumn)
            .append(" IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%.").append(deptId).append(".%' )");
          else sb.append(" OR ").append(createByColumn).append(" = ").append(userId);
        } else if ("5".equals(dataScope)) {
          // 仅本人数据权限
          sb.append(" OR ").append(createByColumn).append(" = ").append(userId);
        }
      }
    }

    // fail-closed：非 admin 且无任何规则 → 只能看自己
    if (sb.length() == 0) {
      return "( " + createByColumn + " = " + userId + " )";
    }
    // 去掉首个 " OR " 前缀，包一层括号
    return "( " + sb.substring(4) + " )";
  }

  // 读 Redis 完整角色数组（含 dataScope），缺失返回 null
  private Role[] readRoles(int userId) {
    String json = redis.get(SysRedisKeys.adminRoles(userId));
    if (json == null || json.isEmpty()) return null;
    try {
      return mapper.readValue(json, Role[].class);
    } catch (Exception e) {
      log.error("read admin roles failed userId={}", userId, e);
      return null;
    }
  }

  // 读 Redis 当前用户部门 id，缺失/非数字返回 null
  private Integer readDeptId(int userId) {
    String v = redis.get(SysRedisKeys.adminDeptId(userId));
    if (v == null || v.isEmpty()) return null;
    try {
      return Integer.valueOf(v.trim());
    } catch (NumberFormatException e) {
      return null;
    }
  }
}
