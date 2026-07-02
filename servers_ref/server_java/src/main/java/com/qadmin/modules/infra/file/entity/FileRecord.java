package com.qadmin.modules.infra.file.entity;

import com.baomidou.mybatisplus.annotation.IdType;
import com.baomidou.mybatisplus.annotation.TableField;
import com.baomidou.mybatisplus.annotation.TableId;
import com.baomidou.mybatisplus.annotation.TableName;
import com.qadmin.common.BaseEntity;

// 文件记录实体（对齐 NestJS file_record.entity.ts，表名 file，程序关联 config_id，物理删）
@TableName("file")
public class FileRecord extends BaseEntity {

  @TableId(value = "id", type = IdType.AUTO)
  private Integer id;

  // 所属存储配置编号
  @TableField("config_id")
  private Integer configId;

  // 原始文件名
  @TableField("name")
  private String name;

  // 存储路径（key）
  @TableField("path")
  private String path;

  // 访问地址
  @TableField("url")
  private String url;

  // 文件类型（MIME）
  @TableField("type")
  private String type;

  // 文件大小（字节）
  @TableField("size")
  private Integer size;

  public Integer getId() { return id; }
  public void setId(Integer v) { this.id = v; }

  public Integer getConfigId() { return configId; }
  public void setConfigId(Integer v) { this.configId = v; }

  public String getName() { return name; }
  public void setName(String v) { this.name = v; }

  public String getPath() { return path; }
  public void setPath(String v) { this.path = v; }

  public String getUrl() { return url; }
  public void setUrl(String v) { this.url = v; }

  public String getType() { return type; }
  public void setType(String v) { this.type = v; }

  public Integer getSize() { return size; }
  public void setSize(Integer v) { this.size = v; }
}
