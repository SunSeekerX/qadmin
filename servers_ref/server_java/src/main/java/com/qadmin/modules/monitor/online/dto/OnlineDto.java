package com.qadmin.modules.monitor.online.dto;

import com.fasterxml.jackson.annotation.JsonIgnoreProperties;

// 在线用户 DTO（对齐 NestJS req-online.dto.ts / res-online.dto.ts）
public final class OnlineDto {

  private OnlineDto() {}

  // 在线用户查询条件
  public static class ReqOnline {
    private String ipaddr;
    private String userName;

    public String getIpaddr() { return ipaddr; }
    public void setIpaddr(String v) { this.ipaddr = v; }

    public String getUserName() { return userName; }
    public void setUserName(String v) { this.userName = v; }
  }

  // 在线用户返回行（字段对齐 ResOnlineDto，从 session JSON 读取）
  // session JSON 含 status/msg/sessionId/jwtToken/infoId 等额外字段，反序列化须忽略未知字段（对齐 NestJS JSON.parse 宽松解析）
  @JsonIgnoreProperties(ignoreUnknown = true)
  public static class ResOnline {
    private String tokenId;
    private String userName;
    private String browser;
    private String deptName;
    private String ipaddr;
    private String loginLocation;
    private String loginTime;
    private String os;
    // 会话剩余秒数（-1=无过期时间）与过期时刻（UTC 裸串，expireSec<0 时为空串），由服务端按 TTL 补齐，非 session JSON 字段
    private long expireSec;
    private String expireTime;

    public String getTokenId() { return tokenId; }
    public void setTokenId(String v) { this.tokenId = v; }

    public String getUserName() { return userName; }
    public void setUserName(String v) { this.userName = v; }

    public String getBrowser() { return browser; }
    public void setBrowser(String v) { this.browser = v; }

    public String getDeptName() { return deptName; }
    public void setDeptName(String v) { this.deptName = v; }

    public String getIpaddr() { return ipaddr; }
    public void setIpaddr(String v) { this.ipaddr = v; }

    public String getLoginLocation() { return loginLocation; }
    public void setLoginLocation(String v) { this.loginLocation = v; }

    public String getLoginTime() { return loginTime; }
    public void setLoginTime(String v) { this.loginTime = v; }

    public String getOs() { return os; }
    public void setOs(String v) { this.os = v; }

    public long getExpireSec() { return expireSec; }
    public void setExpireSec(long v) { this.expireSec = v; }

    public String getExpireTime() { return expireTime; }
    public void setExpireTime(String v) { this.expireTime = v; }
  }
}
