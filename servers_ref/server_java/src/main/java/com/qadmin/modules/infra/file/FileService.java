package com.qadmin.modules.infra.file;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.infra.file.dto.FileDto;
import com.qadmin.modules.infra.file.entity.FileConfig;
import com.qadmin.modules.infra.file.entity.FileRecord;
import com.qadmin.modules.infra.file.mapper.FileConfigMapper;
import com.qadmin.modules.infra.file.mapper.FileRecordMapper;
import com.qadmin.modules.infra.file.storage.FileStorage;
import com.qadmin.modules.infra.file.storage.StorageConfig;
import com.qadmin.modules.infra.file.storage.StorageFactory;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;
import org.springframework.web.multipart.MultipartFile;

// 文件领域服务（对齐 NestJS file.service.ts）。file_config 全局共享无租户
@Service
public class FileService {

  private static final Logger log = LoggerFactory.getLogger(FileService.class);
  private static final DateTimeFormatter DATE_FMT = DateTimeFormatter.ofPattern("yyyy/MM/dd");
  // 存储类型白名单：源头封堵未知值写入共享表（对齐 NestJS @IsIn）
  private static final java.util.Set<String> STORAGES = java.util.Set.of("local", "s3", "ftp", "sftp");
  private static final java.util.Set<String> SUPPORTED_MASTER_STORAGES = java.util.Set.of("local", "s3", "ftp", "sftp");

  private final FileConfigMapper configMapper;
  private final FileRecordMapper fileMapper;

  // L1 缓存主配置，配置变更时清空（对齐 NestJS masterCache，每实例一份）
  private volatile FileConfig masterCache;

  public FileService(FileConfigMapper configMapper, FileRecordMapper fileMapper) {
    this.configMapper = configMapper;
    this.fileMapper = fileMapper;
  }

  // 取主配置（master=1），缓存命中直接返回，未配置抛错（对齐 getMasterConfig）
  public FileConfig getMasterConfig() {
    FileConfig cache = masterCache;
    if (cache == null) {
      cache = configMapper.selectOne(new QueryWrapper<FileConfig>().eq("master", "1").last("limit 1"));
      masterCache = cache;
    }
    if (cache == null) throw new ApiException("未配置主文件存储，请先在文件配置中设置主配置");
    return cache;
  }

  // 上传：走主配置，按日期+UUID 生成 key，落存储 + 写记录（对齐 upload）
  public FileRecord upload(MultipartFile file) {
    if (file == null || file.isEmpty()) throw new ApiException("未接收到上传文件");
    FileConfig config = getMasterConfig();
    FileStorage storage = StorageFactory.create(config.getStorage(), config.getConfig());
    String originalName = file.getOriginalFilename();
    String ext = extractExt(originalName);
    String storagePath = LocalDateTime.now(ZoneOffset.UTC).format(DATE_FMT) + "/" + UUID.randomUUID().toString().replace("-", "") + ext;
    byte[] bytes = readBytes(file);
    String url = storage.upload(storagePath, bytes, file.getContentType());
    FileRecord record = new FileRecord();
    record.setConfigId(config.getId());
    record.setName(originalName);
    record.setPath(storagePath);
    record.setUrl(url);
    record.setType(file.getContentType());
    record.setSize((int) file.getSize());
    fileMapper.insert(record);
    return record;
  }

  // 下载：取记录对应存储的内容（对齐 getContent）
  public FileContent getContent(Integer id) {
    FileRecord record = fileMapper.selectById(id);
    if (record == null) throw new ApiException("文件不存在");
    FileConfig config = configMapper.selectById(record.getConfigId());
    if (config == null) throw new ApiException("文件存储配置不存在");
    FileStorage storage = StorageFactory.create(config.getStorage(), config.getConfig());
    return new FileContent(record, storage.getContent(record.getPath()));
  }

  // 分页查询文件（对齐 fileList，按 id 降序）
  public PageTable fileList(FileDto.ReqFileList query) {
    QueryWrapper<FileRecord> qw = new QueryWrapper<>();
    if (query.getName() != null && !query.getName().isEmpty()) qw.like("name", query.getName());
    qw.orderByDesc("id");
    Page<FileRecord> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<FileRecord> result = fileMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 删除文件：先删存储再删记录（对齐 deleteFile，批量）
  public void deleteFile(List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    List<FileRecord> records = fileMapper.selectByIds(idArr);
    if (records.isEmpty()) return;
    // 按 configId 取一次配置，避免逐条查
    Map<Integer, FileConfig> configMap = new HashMap<>();
    for (FileRecord record : records) {
      FileConfig config = configMap.computeIfAbsent(record.getConfigId(), configMapper::selectById);
      if (config != null) StorageFactory.create(config.getStorage(), config.getConfig()).delete(record.getPath());
    }
    fileMapper.deleteByIds(idArr);
  }

  // ========== 存储配置 ==========

  // 新增存储配置（对齐 addConfig，master 缺省 0）
  public void addConfig(FileDto.ReqSaveFileConfig dto, String userName) {
    if (dto.getName() == null || dto.getConfig() == null) throw new ApiException("参数校验失败");
    String storage = dto.getStorage();
    if (storage == null || !STORAGES.contains(storage)) throw new ApiException("不支持的存储类型: " + storage);
    FileConfig config = new FileConfig();
    config.setName(dto.getName());
    config.setStorage(storage);
    config.setConfig(dto.getConfig());
    config.setMaster(dto.getMaster() == null ? "0" : dto.getMaster());
    config.setRemark(dto.getRemark());
    config.setCreateBy(userName);
    config.setUpdateBy(userName);
    configMapper.insert(config);
    masterCache = null;
  }

  // 编辑存储配置（对齐 updateConfig）
  public void updateConfig(FileDto.ReqSaveFileConfig dto, String userName) {
    if (dto.getName() == null || dto.getConfig() == null) throw new ApiException("参数校验失败");
    String storage = dto.getStorage();
    if (storage == null || !STORAGES.contains(storage)) throw new ApiException("不支持的存储类型: " + storage);
    FileConfig exist = configMapper.selectById(dto.getId());
    if (exist == null) throw new ApiException("存储配置不存在");
    FileConfig config = new FileConfig();
    config.setId(dto.getId());
    config.setName(dto.getName());
    config.setStorage(storage);
    // 合并密钥：回传打码占位或空的子键保留原值，避免出参打码后编辑保存覆盖真实凭据（对齐 NestJS mergeConfigSecrets）
    config.setConfig(mergeConfigSecrets(dto.getConfig(), exist.getConfig()));
    config.setMaster(dto.getMaster());
    config.setRemark(dto.getRemark());
    config.setUpdateBy(userName);
    config.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    configMapper.updateById(config);
    masterCache = null;
  }

  // 设为主配置：清掉其他主标记，仅此一个为主（对齐 setMaster）
  public void setMaster(Integer id, String userName) {
    FileConfig exist = configMapper.selectById(id);
    if (exist == null) throw new ApiException("存储配置不存在");
    if (exist.getStorage() == null || !SUPPORTED_MASTER_STORAGES.contains(exist.getStorage())) {
      throw new ApiException("当前不支持该存储类型作为主配置: " + exist.getStorage());
    }
    LocalDateTime now = LocalDateTime.now(ZoneOffset.UTC);
    // 先清掉当前所有主标记
    configMapper.update(null, new UpdateWrapper<FileConfig>()
        .set("master", "0").set("update_by", userName).set("update_time", now).eq("master", "1"));
    // 再设此条为主
    configMapper.update(null, new UpdateWrapper<FileConfig>()
        .set("master", "1").set("update_by", userName).set("update_time", now).eq("id", id));
    masterCache = null;
  }

  // 删除存储配置（对齐 deleteConfig，批量物理删）
  public void deleteConfig(List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    configMapper.deleteByIds(idArr);
    masterCache = null;
  }

  // 分页查询存储配置（对齐 configList，按 create_time 升序）
  public PageTable configList(FileDto.ReqFileConfigList query) {
    QueryWrapper<FileConfig> qw = new QueryWrapper<>();
    if (query.getName() != null && !query.getName().isEmpty()) qw.like("name", query.getName());
    qw.orderByAsc("create_time");
    Page<FileConfig> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<FileConfig> result = configMapper.selectPage(page, qw);
    // 出参打码 config 内密钥子键(accessKey/secretKey/password)，endpoint/bucket 等仍可见（对齐 NestJS maskConfig）
    for (FileConfig row : result.getRecords()) maskConfig(row.getConfig());
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // config 内密钥子键出参打码（不影响 endpoint/bucket/host 等可见字段，对齐 NestJS maskConfig）
  private void maskConfig(StorageConfig config) {
    if (config == null) return;
    if (config.getAccessKey() != null && !config.getAccessKey().isEmpty()) config.setAccessKey("******");
    if (config.getSecretKey() != null && !config.getSecretKey().isEmpty()) config.setSecretKey("******");
    if (config.getPassword() != null && !config.getPassword().isEmpty()) config.setPassword("******");
  }

  // 合并密钥子键：incoming 内 accessKey/secretKey/password 若为打码占位或空则保留 existing 原值（对齐 NestJS mergeConfigSecrets）
  private StorageConfig mergeConfigSecrets(StorageConfig incoming, StorageConfig existing) {
    if (incoming == null) return existing;
    if (existing == null) return incoming;
    if (com.qadmin.common.Sensitive.isMaskedOrEmpty(incoming.getAccessKey())) incoming.setAccessKey(existing.getAccessKey());
    if (com.qadmin.common.Sensitive.isMaskedOrEmpty(incoming.getSecretKey())) incoming.setSecretKey(existing.getSecretKey());
    if (com.qadmin.common.Sensitive.isMaskedOrEmpty(incoming.getPassword())) incoming.setPassword(existing.getPassword());
    return incoming;
  }

  // 取扩展名（含点，小写），无则空串
  private String extractExt(String originalName) {
    if (originalName == null) return "";
    int dot = originalName.lastIndexOf('.');
    return dot >= 0 ? originalName.substring(dot).toLowerCase() : "";
  }

  // 读取上传文件字节
  private byte[] readBytes(MultipartFile file) {
    try {
      return file.getBytes();
    } catch (Exception e) {
      log.error("read upload file bytes failed", e);
      throw new ApiException("读取上传文件失败");
    }
  }

  // 下载内容载体：记录 + 字节
  public static class FileContent {
    private final FileRecord record;
    private final byte[] content;

    public FileContent(FileRecord record, byte[] content) {
      this.record = record;
      this.content = content;
    }

    public FileRecord getRecord() { return record; }
    public byte[] getContent() { return content; }
  }
}
