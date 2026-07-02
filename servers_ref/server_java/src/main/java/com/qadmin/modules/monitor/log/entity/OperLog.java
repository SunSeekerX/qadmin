package com.qadmin.modules.monitor.log.entity;

import java.time.LocalDateTime;

import com.alibaba.excel.annotation.ExcelIgnore;
import com.alibaba.excel.annotation.ExcelProperty;
import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;

// 操作日志实体（对齐 NestJS oper_log.entity.ts）。纯日志表无基类，status 为 int，errorMsg 列名驼峰需显式
// @ExcelProperty/@ExcelIgnore 对齐 NestJS @Excel 导出列（不做字典翻译，导出原始值）
@TableName("mon_oper_log")
public class OperLog {

  @TableId(value = "oper_id", type = IdType.AUTO)
  @ExcelIgnore
  private Integer operId;

  @TableField("title")
  @ExcelProperty("模块标题")
  private String title;

  @TableField("business_type")
  @ExcelProperty("业务类型")
  private String businessType;

  @TableField("method")
  @ExcelProperty("方法名称")
  private String method;

  @TableField("request_method")
  @ExcelProperty("请求方式")
  private String requestMethod;

  @TableField("operator_type")
  @ExcelIgnore
  private String operatorType;

  @TableField("oper_name")
  @ExcelProperty("操作人员")
  private String operName;

  @TableField("dept_name")
  @ExcelIgnore
  private String deptName;

  @TableField("oper_url")
  @ExcelProperty("请求URL")
  private String operUrl;

  @TableField("oper_ip")
  @ExcelProperty("主机地址")
  private String operIp;

  @TableField("oper_location")
  @ExcelProperty("操作地点")
  private String operLocation;

  @TableField("oper_param")
  @ExcelIgnore
  private String operParam;

  @TableField("json_result")
  @ExcelIgnore
  private String jsonResult;

  @TableField("status")
  @ExcelProperty("操作状态")
  private Integer status;

  @TableField("errorMsg")
  @ExcelIgnore
  private String errorMsg;

  @TableField("oper_time")
  @ExcelProperty("操作时间")
  private LocalDateTime operTime;

  public Integer getOperId() { return operId; }
  public void setOperId(Integer v) { this.operId = v; }

  public String getTitle() { return title; }
  public void setTitle(String v) { this.title = v; }

  public String getBusinessType() { return businessType; }
  public void setBusinessType(String v) { this.businessType = v; }

  public String getMethod() { return method; }
  public void setMethod(String v) { this.method = v; }

  public String getRequestMethod() { return requestMethod; }
  public void setRequestMethod(String v) { this.requestMethod = v; }

  public String getOperatorType() { return operatorType; }
  public void setOperatorType(String v) { this.operatorType = v; }

  public String getOperName() { return operName; }
  public void setOperName(String v) { this.operName = v; }

  public String getDeptName() { return deptName; }
  public void setDeptName(String v) { this.deptName = v; }

  public String getOperUrl() { return operUrl; }
  public void setOperUrl(String v) { this.operUrl = v; }

  public String getOperIp() { return operIp; }
  public void setOperIp(String v) { this.operIp = v; }

  public String getOperLocation() { return operLocation; }
  public void setOperLocation(String v) { this.operLocation = v; }

  public String getOperParam() { return operParam; }
  public void setOperParam(String v) { this.operParam = v; }

  public String getJsonResult() { return jsonResult; }
  public void setJsonResult(String v) { this.jsonResult = v; }

  public Integer getStatus() { return status; }
  public void setStatus(Integer v) { this.status = v; }

  public String getErrorMsg() { return errorMsg; }
  public void setErrorMsg(String v) { this.errorMsg = v; }

  public LocalDateTime getOperTime() { return operTime; }
  public void setOperTime(LocalDateTime v) { this.operTime = v; }
}
