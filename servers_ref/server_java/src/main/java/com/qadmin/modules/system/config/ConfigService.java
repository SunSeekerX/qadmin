package com.qadmin.modules.system.config;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.List;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.config.dto.ConfigDto;
import com.qadmin.modules.system.config.entity.Config;
import com.qadmin.modules.system.config.mapper.ConfigMapper;
import com.qadmin.config.AppProperties;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.springframework.stereotype.Service;

// 参数配置领域服务（对齐 NestJS sys-config.service.ts）。configValue 走 L2 lazy read-through 缓存
@Service
public class ConfigService {

  private final ConfigMapper configMapper;
  private final RedisService redis;
  private final AppProperties props;

  public ConfigService(ConfigMapper configMapper, RedisService redis, AppProperties props) {
    this.configMapper = configMapper;
    this.redis = redis;
    this.props = props;
  }

  public AppProperties getAppProperties() {
    return props;
  }

  // 新增或编辑参数（对齐 addOrUpdate，configKey 唯一校验）
  public void addOrUpdate(ConfigDto.ReqSaveConfig dto, String userName) {
    Config exist = findByConfigKey(dto.getConfigKey(), dto.getConfigId());
    if (exist != null) throw new ApiException("参数键值已存在，请更换");
    // 编辑时取改前记录，用于改键后删旧 key 缓存（对齐 NestJS existing）
    Config before = dto.getConfigId() != null ? findById(dto.getConfigId()) : null;
    Config config = new Config();
    config.setConfigName(dto.getConfigName());
    config.setConfigKey(dto.getConfigKey());
    config.setConfigValue(dto.getConfigValue());
    config.setConfigType(dto.getConfigType());
    config.setRemark(dto.getRemark());
    if (dto.getConfigId() != null) {
      config.setConfigId(dto.getConfigId());
      config.setUpdateBy(userName);
      config.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
      configMapper.updateById(config);
    } else {
      config.setCreateBy(userName);
      config.setUpdateBy(userName);
      configMapper.insert(config);
    }
    // 改键后旧 key 缓存失效 + 新 key 缓存失效，再跨进程广播（对齐 NestJS）
    if (before != null && !before.getConfigKey().equals(dto.getConfigKey())) redis.delete(SysRedisKeys.sysConfig(before.getConfigKey()));
    redis.delete(SysRedisKeys.sysConfig(dto.getConfigKey()));
    broadcastConfigChange();
  }

  // 配置变更跨进程广播：INCR 版本号再 PUBLISH，让持 L1 内存缓存的他端(NestJS)失效（对齐 NestJS broadcastConfigChange）
  private void broadcastConfigChange() {
    Long version = redis.incr(SysRedisKeys.CONFIG_VERSION);
    redis.publish(SysRedisKeys.CONFIG_REFRESH_CHANNEL, String.valueOf(version));
  }

  // 参数分页列表（对齐 list，configName/configKey 模糊、configType 精确、时间区间 +1 天）
  public PageTable list(ConfigDto.ReqConfigList query) {
    QueryWrapper<Config> qw = new QueryWrapper<>();
    if (query.getConfigName() != null && !query.getConfigName().isEmpty()) qw.like("config_name", query.getConfigName());
    if (query.getConfigKey() != null && !query.getConfigKey().isEmpty()) qw.like("config_key", query.getConfigKey());
    if (query.getConfigType() != null && !query.getConfigType().isEmpty()) qw.eq("config_type", query.getConfigType());
    // 时间区间按业务时区→UTC 转换（右闭、单边可用、DST 安全，对齐 NestJS bizDateRangeWhere）
    com.qadmin.common.BizDateRange.apply(qw, "create_time", query.getBeginTime(), query.getEndTime());
    Page<Config> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Config> result = configMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 通过 id 查参数（对齐 findById）
  public Config findById(Integer configId) {
    return configMapper.selectById(configId);
  }

  // 通过 id 数组删除（物理删，批量，对齐 delete）
  public void delete(List<Integer> configIdArr) {
    if (configIdArr == null || configIdArr.isEmpty()) return;
    // 先取被删项的 configKey，删后失效其缓存 key（对齐 NestJS items.map(SysKeys.config)）
    List<Config> items = configMapper.selectByIds(configIdArr);
    configMapper.deleteByIds(configIdArr);
    List<String> cacheKeys = items.stream().map(it -> SysRedisKeys.sysConfig(it.getConfigKey())).toList();
    redis.delete(cacheKeys);
    broadcastConfigChange();
  }

  // 通过参数键名查询（排除自身，对齐 findByConfigKey）
  public Config findByConfigKey(String configKey, Integer configId) {
    QueryWrapper<Config> qw = new QueryWrapper<>();
    qw.eq("config_key", configKey);
    if (configId != null) qw.ne("config_id", configId);
    qw.last("LIMIT 1");
    return configMapper.selectOne(qw);
  }

  // 通过参数键名懒查参数值并写入 L2 缓存（对齐 lazyFindByConfigKey，缺失写空串缓存返回空串）
  public String lazyFindByConfigKey(String configKey) {
    String cached = redis.get(SysRedisKeys.sysConfig(configKey));
    if (cached != null) return cached;
    QueryWrapper<Config> qw = new QueryWrapper<>();
    qw.eq("config_key", configKey).last("LIMIT 1");
    Config config = configMapper.selectOne(qw);
    String configValue = config != null ? config.getConfigValue() : "";
    redis.set(SysRedisKeys.sysConfig(configKey), configValue);
    return configValue;
  }

  // 清除参数缓存（SCAN+DEL，对齐 refreshCache）；清完跨进程广播让他端 L1 缓存失效
  public void refreshCache() {
    List<String> keys = redis.scan(SysRedisKeys.SYS_CONFIG_PATTERN, 100);
    redis.delete(keys);
    broadcastConfigChange();
  }

}
