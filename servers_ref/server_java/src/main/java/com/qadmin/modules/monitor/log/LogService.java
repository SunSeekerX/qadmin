package com.qadmin.modules.monitor.log;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.IpUtil;
import com.qadmin.common.PageTable;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.monitor.log.dto.LogDto;
import com.qadmin.modules.monitor.log.entity.Logininfor;
import com.qadmin.modules.monitor.log.entity.OperLog;
import com.qadmin.modules.monitor.log.mapper.LogininforMapper;
import com.qadmin.modules.monitor.log.mapper.OperLogMapper;
import com.qadmin.shared.AdminSessions;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import jakarta.servlet.http.HttpServletRequest;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 日志领域服务（对齐 NestJS log.service.ts）。登录日志 + 在线 session 缓存 + 操作日志查删
@Service
public class LogService {

  private static final Logger log = LoggerFactory.getLogger(LogService.class);
  // NestJS loginTime 格式 YYYY-MM-DDTHH:mm:ss（无毫秒无时区，墙钟）
  private static final DateTimeFormatter LOGIN_TIME_FMT = DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss");

  private final LogininforMapper logininforMapper;
  private final OperLogMapper operLogMapper;
  private final RedisService redis;
  private final ObjectMapper mapper;
  private final AppProperties props;

  public LogService(LogininforMapper logininforMapper, OperLogMapper operLogMapper,
                    RedisService redis, ObjectMapper mapper, AppProperties props) {
    this.logininforMapper = logininforMapper;
    this.operLogMapper = operLogMapper;
    this.redis = redis;
    this.mapper = mapper;
    this.props = props;
  }

  // 写一行登录日志 + 登录成功时写在线 session key（对齐 addLogininfor）
  // tokenKeyPrefix 形如 admin:user:token:{uid}（NestJS 用它判定 status，非空=成功）
  // sessionId/jwtToken 仅成功时传，用于多会话强退精确撤销
  public void addLogininfor(HttpServletRequest request, String username, String msg, boolean success,
                            Integer userId, String deptName, String sessionId, String jwtToken) {
    Logininfor row = new Logininfor();
    String ip = IpUtil.getReqIp(request);
    String[] ua = IpUtil.parseUa(request.getHeader("user-agent"));
    String loginLocation = IpUtil.getLocation(ip, props.isIpLocationEnable());
    String loginTimeStr = LocalDateTime.now(ZoneOffset.UTC).format(LOGIN_TIME_FMT);

    row.setUserName(username == null ? "" : username);
    row.setIpaddr(ip);
    row.setLoginLocation(loginLocation);
    row.setBrowser(ua[0]);
    row.setOs(ua[1]);
    row.setStatus(success ? "0" : "1");
    row.setMsg(msg);
    row.setLoginTime(LocalDateTime.parse(loginTimeStr, LOGIN_TIME_FMT));

    // 成功登录写在线 session（key: admin:online:token:{uid}:{sid}）
    if (success && userId != null) {
      String onlineKey = sessionId != null
          ? SysRedisKeys.adminOnlineSession(userId, sessionId)
          : SysRedisKeys.adminOnline(userId);
      Map<String, Object> online = new LinkedHashMap<>();
      online.put("userName", row.getUserName());
      online.put("ipaddr", ip);
      online.put("loginLocation", loginLocation);
      online.put("browser", ua[0]);
      online.put("os", ua[1]);
      online.put("status", row.getStatus());
      online.put("msg", msg);
      online.put("loginTime", loginTimeStr);
      online.put("tokenId", onlineKey);
      online.put("deptName", deptName == null ? "" : deptName);
      online.put("sessionId", sessionId);
      online.put("jwtToken", jwtToken);
      try {
        AdminSessions.writeOnline(redis, userId, sessionId, jwtToken, onlineKey, mapper.writeValueAsString(online));
      } catch (Exception e) {
        log.error("[log] 写在线 session 失败 userId={}", userId, e);
      }
    }
    // 日志表显式 INSERT（loginTime 已设，无审计列）
    logininforMapper.insert(row);
  }

  // ========== 操作日志 ==========

  // 新增操作日志（拦截器调用，operTime 已由拦截器设置）
  public void addOperLog(OperLog operLog) {
    operLogMapper.insert(operLog);
  }

  // 分页查询操作日志（对齐 operLogList）
  public PageTable operLogList(LogDto.ReqOperLog query) {
    QueryWrapper<OperLog> qw = buildOperLogWrapper(query);
    Page<OperLog> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<OperLog> result = operLogMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 导出用：取全部匹配行（不分页）
  public List<OperLog> operLogListAll(LogDto.ReqOperLog query) {
    return operLogMapper.selectList(buildOperLogWrapper(query));
  }

  private QueryWrapper<OperLog> buildOperLogWrapper(LogDto.ReqOperLog query) {
    QueryWrapper<OperLog> qw = new QueryWrapper<>();
    if (query.getTitle() != null && !query.getTitle().isEmpty()) qw.like("title", query.getTitle());
    if (query.getOperName() != null && !query.getOperName().isEmpty()) qw.like("oper_name", query.getOperName());
    if (query.getBusinessType() != null && !query.getBusinessType().isEmpty()) qw.eq("business_type", query.getBusinessType());
    if (query.getStatus() != null) qw.eq("status", query.getStatus());
    // 时间区间按业务时区→UTC 转换（右闭、单边可用、DST 安全，对齐 NestJS bizDateRangeWhere）
    com.qadmin.common.BizDateRange.apply(qw, "oper_time", query.getBeginTime(), query.getEndTime());
    // 后端排序（对齐 NestJS：先用户指定列，再固定按 operTime DESC 兜底）
    applyOrder(qw, query.getOrderByColumn(), query.getIsAsc());
    qw.orderByDesc("oper_time");
    return qw;
  }

  // 删除操作日志（批量 IN 一条 SQL）
  public void deleteOperLog(List<Integer> ids) {
    if (ids != null && !ids.isEmpty()) operLogMapper.deleteByIds(ids);
  }

  // 清空操作日志
  public void cleanOperLog() {
    operLogMapper.delete(new QueryWrapper<>());
  }

  // ========== 登录日志 ==========

  // 分页查询登录日志（对齐 logininforList）
  public PageTable logininforList(LogDto.ReqLogininfor query) {
    QueryWrapper<Logininfor> qw = buildLogininforWrapper(query);
    Page<Logininfor> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Logininfor> result = logininforMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 导出用：取全部匹配行（不分页）
  public List<Logininfor> logininforListAll(LogDto.ReqLogininfor query) {
    return logininforMapper.selectList(buildLogininforWrapper(query));
  }

  private QueryWrapper<Logininfor> buildLogininforWrapper(LogDto.ReqLogininfor query) {
    QueryWrapper<Logininfor> qw = new QueryWrapper<>();
    if (query.getIpaddr() != null && !query.getIpaddr().isEmpty()) qw.like("ipaddr", query.getIpaddr());
    if (query.getUserName() != null && !query.getUserName().isEmpty()) qw.like("user_name", query.getUserName());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    // 时间区间按业务时区→UTC 转换（右闭、单边可用、DST 安全，对齐 NestJS bizDateRangeWhere）
    com.qadmin.common.BizDateRange.apply(qw, "login_time", query.getBeginTime(), query.getEndTime());
    applyOrder(qw, query.getOrderByColumn(), query.getIsAsc());
    return qw;
  }

  // 删除登录日志（批量 IN 一条 SQL）
  public void deleteLogininfor(List<Integer> ids) {
    if (ids != null && !ids.isEmpty()) logininforMapper.deleteByIds(ids);
  }

  // 清空登录日志
  public void cleanLogininfor() {
    logininforMapper.delete(new QueryWrapper<>());
  }

  // ========== 内部工具 ==========

  // 后端排序：orderByColumn 为驼峰属性名，转下划线列；isAsc=descending 时降序，否则升序（对齐 NestJS）
  private void applyOrder(QueryWrapper<?> qw, String orderByColumn, String isAsc) {
    if (orderByColumn == null || orderByColumn.isEmpty()) return;
    String column = camelToUnderscore(orderByColumn);
    boolean asc = !"descending".equals(isAsc);
    qw.orderBy(true, asc, column);
  }

  // 驼峰转下划线（orderByColumn 用）
  private String camelToUnderscore(String s) {
    StringBuilder sb = new StringBuilder();
    for (char c : s.toCharArray()) {
      if (Character.isUpperCase(c)) sb.append('_').append(Character.toLowerCase(c));
      else sb.append(c);
    }
    return sb.toString();
  }
}
