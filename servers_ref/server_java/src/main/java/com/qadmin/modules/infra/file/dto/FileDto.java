package com.qadmin.modules.infra.file.dto;

import com.qadmin.common.PageQuery;
import com.qadmin.modules.infra.file.storage.StorageConfig;

// 文件模块 DTO 集中文件（对齐 NestJS infra/file/file.dto.ts）
public class FileDto {

  private FileDto() {}

  // 新增/编辑存储配置（对齐 ReqAddFileConfigDto / ReqUpdateFileConfigDto，编辑时带 id）
  public static class ReqSaveFileConfig {
    private Integer id;
    private String name;
    private String storage;
    private StorageConfig config;
    private String master;
    private String remark;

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

    public String getRemark() { return remark; }
    public void setRemark(String v) { this.remark = v; }
  }

  // 分页查询存储配置（对齐 ReqFileConfigListDto）
  public static class ReqFileConfigList extends PageQuery {
    private String name;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }
  }

  // 分页查询文件（对齐 ReqFileListDto）
  public static class ReqFileList extends PageQuery {
    private String name;

    public String getName() { return name; }
    public void setName(String v) { this.name = v; }
  }
}
