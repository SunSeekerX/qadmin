package com.qadmin.modules.monitor.log.entity;

import java.time.LocalDateTime;

import com.alibaba.excel.annotation.ExcelIgnore;
import com.alibaba.excel.annotation.ExcelProperty;
import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;

// 登录日志实体（对齐 NestJS logininfor.entity.ts）。纯日志表无基类、无审计列，仅 login_time
// @ExcelProperty/@ExcelIgnore 对齐 NestJS @Excel 导出列（不做字典翻译，导出原始值）
@TableName("mon_logininfor")
public class Logininfor {

  @TableId(value = "info_id", type = IdType.AUTO)
  @ExcelIgnore
  private Integer infoId;

  @TableField("user_name")
  @ExcelProperty("用户账号")
  private String userName;

  @TableField("ipaddr")
  @ExcelProperty("登录IP地址")
  private String ipaddr;

  @TableField("login_location")
  @ExcelProperty("登录地点")
  private String loginLocation;

  @TableField("browser")
  @ExcelProperty("浏览器类型")
  private String browser;

  @TableField("os")
  @ExcelProperty("操作系统")
  private String os;

  // 登录状态（0成功 1失败）
  @TableField("status")
  @ExcelProperty("登录状态")
  private String status;

  @TableField("msg")
  @ExcelProperty("提示消息")
  private String msg;

  @TableField("login_time")
  @ExcelProperty("访问时间")
  private LocalDateTime loginTime;

  public Integer getInfoId() { return infoId; }
  public void setInfoId(Integer v) { this.infoId = v; }

  public String getUserName() { return userName; }
  public void setUserName(String v) { this.userName = v; }

  public String getIpaddr() { return ipaddr; }
  public void setIpaddr(String v) { this.ipaddr = v; }

  public String getLoginLocation() { return loginLocation; }
  public void setLoginLocation(String v) { this.loginLocation = v; }

  public String getBrowser() { return browser; }
  public void setBrowser(String v) { this.browser = v; }

  public String getOs() { return os; }
  public void setOs(String v) { this.os = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }

  public String getMsg() { return msg; }
  public void setMsg(String v) { this.msg = v; }

  public LocalDateTime getLoginTime() { return loginTime; }
  public void setLoginTime(LocalDateTime v) { this.loginTime = v; }
}
