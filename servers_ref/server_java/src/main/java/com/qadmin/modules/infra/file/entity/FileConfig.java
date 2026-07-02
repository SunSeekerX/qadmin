package com.qadmin.modules.infra.file.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.baomidou.mybatisplus.extension.handlers.JacksonTypeHandler;
import com.qadmin.common.BaseEntity;
import com.qadmin.modules.infra.file.storage.StorageConfig;

// 文件存储配置实体（对齐 NestJS file_config.entity.ts，表名 file_config，全局共享无租户，物理删）
// config 列是 JSON，用 JacksonTypeHandler 映射成 StorageConfig；autoResultMap 让 typeHandler 在查询时生效
@TableName(value = "file_config", autoResultMap = true)
public class FileConfig extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  @TableField("name")
  private String name;

  // 存储类型（local/s3/ftp/sftp）
  @TableField("storage")
  private String storage;

  // 存储参数 JSON
  @TableField(value = "config", typeHandler = JacksonTypeHandler.class)
  private StorageConfig config;

  // 是否主配置（0否 1是），上传走主配置
  @TableField("master")
  private String master;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getStorage() { return storage; }
  public void setStorage(String v) { this.storage = v; }

  public StorageConfig getConfig() { return config; }
  public void setConfig(StorageConfig v) { this.config = v; }

  public String getMaster() { return master; }
  public void setMaster(String v) { this.master = v; }
}
