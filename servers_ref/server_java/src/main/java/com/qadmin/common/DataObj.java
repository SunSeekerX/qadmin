package com.qadmin.common;

// 对齐 NestJS types.ts DataObj：把值包进 data 字段，使响应出现嵌套的 data 键
// 用法对照 NestJS 各 controller：
// - 单实体/详情/树/getInfo/getRouters 等 → return DataObj.create(x) → {code,msg,data:x}
// - 分页 → return new PageTable(rows,total) → {code,msg,rows,total}（扁平）
// - 登录 → return Map.of("token", jwt) → {code,msg,token}（扁平）
// - 纯成功 → return null → {code,msg}
public class DataObj<T> {

  private final T data;

  public DataObj(T data) {
    this.data = data;
  }

  public static <T> DataObj<T> create(T data) {
    return new DataObj<>(data);
  }

  public T getData() {
    return data;
  }
}
