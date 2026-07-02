package com.qadmin.common;

import com.fasterxml.jackson.databind.node.JsonNodeFactory;
import com.fasterxml.jackson.databind.node.ObjectNode;

// 纯成功返回哨兵（对齐 NestJS「controller return null → {code,msg}」）。
// controller 无 data 的成功端点 return Ok.success()；GlobalResponseAdvice 见到已带 code 的 ObjectNode 直接透传，
// 不二次包装。必须用此代替裸 return null——Spring 对返回 null 的 Object 方法会跳过 ResponseBodyAdvice、写空 body。
public final class Ok {

  private Ok() {}

  public static ObjectNode success() {
    ObjectNode node = JsonNodeFactory.instance.objectNode();
    node.put("code", 200);
    node.put("msg", "Ok");
    return node;
  }
}
