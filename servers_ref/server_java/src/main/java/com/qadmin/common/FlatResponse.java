package com.qadmin.common;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ObjectNode;
import org.springframework.stereotype.Component;

// 构造 NestJS 风格响应包络：{code,msg,data}——data 一律嵌套在 data 字段下（非平铺）
// 严格复刻 NestJS AjaxResult.success(data)：ReponseTransformInterceptor 对所有非 @Keep 返回走 AjaxResult.success(data)，
// 其构造函数是 this.data=data（嵌套），活体验证(2026-07-01) login/getInfo/list 均为 {code,msg,data:{...}}。
// data==null 时省略 data 字段（对齐 AjaxResult 构造：data!=null 才赋值）。
// 用同一个 Spring ObjectMapper 转换，保证时间字段按 UTC+Z 序列化。
@Component
public class FlatResponse {

  private final ObjectMapper mapper;

  public FlatResponse(ObjectMapper mapper) {
    this.mapper = mapper;
  }

  public ObjectNode ok(Object data) {
    return build(200, "Ok", data);
  }

  public ObjectNode error(int code, String msg) {
    return build(code, msg, null);
  }

  // 错误响应 + 语言无关错误码字段（i18n 契约 4.3）：bizCode 非空时在根层加 "errCode"=语义码
  // 成功响应永不带 errCode；无语义码的 literal 异常传 null 走上面的两参重载
  public ObjectNode error(int code, String msg, String bizCode) {
    ObjectNode root = build(code, msg, null);
    if (bizCode != null && !bizCode.isEmpty()) root.put("errCode", bizCode);
    return root;
  }

  public ObjectNode build(int code, String msg, Object data) {
    ObjectNode root = mapper.createObjectNode();
    root.put("code", code);
    root.put("msg", msg);
    // data 非空才嵌套到 data 字段（对齐 NestJS AjaxResult：data!=null 时 this.data=data）
    // DataObj 已在 advice 层解包为其内层值，PageTable/Map/实体等在此统一包一层 data
    if (data != null) root.set("data", mapper.valueToTree(data));
    return root;
  }
}
