package com.qadmin.modules.system.sensitive_word.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 敏感词实体（对齐 NestJS sensitive_word.entity.ts，表名 sensitive_word，全局共享不隔离租户，物理删）
// 列以 init.sql 为准：id int auto / word varchar64 / status char1 默认'0' + BaseEntity 审计列
@TableName("sensitive_word")
public class SensitiveWord extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("word")
  private String word;

  @TableField("status")
  private String status;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getWord() { return word; }
  public void setWord(String v) { this.word = v; }

  public String getStatus() { return status; }
  public void setStatus(String v) { this.status = v; }
}
