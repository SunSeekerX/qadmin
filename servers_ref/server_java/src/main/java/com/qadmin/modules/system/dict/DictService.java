package com.qadmin.modules.system.dict;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.List;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.fasterxml.jackson.core.type.TypeReference;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.dict.dto.DictDto;
import com.qadmin.modules.system.dict.entity.DictData;
import com.qadmin.modules.system.dict.entity.DictType;
import com.qadmin.modules.system.dict.mapper.DictDataMapper;
import com.qadmin.modules.system.dict.mapper.DictTypeMapper;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 字典领域服务（对齐 NestJS dict.service.ts）。字典数据按 dictType 字符串关联，程序化查 dict_type
@Service
public class DictService {

  private static final Logger log = LoggerFactory.getLogger(DictService.class);
  private final DictTypeMapper dictTypeMapper;
  private final DictDataMapper dictDataMapper;
  private final RedisService redis;
  private final ObjectMapper mapper;

  public DictService(DictTypeMapper dictTypeMapper, DictDataMapper dictDataMapper, RedisService redis, ObjectMapper mapper) {
    this.dictTypeMapper = dictTypeMapper;
    this.dictDataMapper = dictDataMapper;
    this.redis = redis;
    this.mapper = mapper;
  }

  // ========== 字典类型 ==========

  // 新增或编辑字典类型（对齐 addOrUpdateType，dictType 唯一校验）
  public void addOrUpdateType(DictDto.ReqSaveDictType dto, String userName) {
    DictType exist = findByDictType(dto.getDictType(), dto.getDictId());
    if (exist != null) throw new ApiException("该字典类型已存在，请更换");
    DictType dictType = new DictType();
    dictType.setDictName(dto.getDictName());
    dictType.setDictType(dto.getDictType());
    dictType.setStatus(dto.getStatus());
    dictType.setRemark(dto.getRemark());
    if (dto.getDictId() != null) {
      dictType.setDictId(dto.getDictId());
      dictType.setUpdateBy(userName);
      dictType.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
      dictTypeMapper.updateById(dictType);
    } else {
      dictType.setCreateBy(userName);
      dictType.setUpdateBy(userName);
      dictTypeMapper.insert(dictType);
    }
  }

  // 字典类型分页列表（对齐 typeList，create_time 升序）
  public PageTable typeList(DictDto.ReqDictTypeList query) {
    QueryWrapper<DictType> qw = new QueryWrapper<>();
    if (query.getDictName() != null && !query.getDictName().isEmpty()) qw.like("dict_name", query.getDictName());
    if (query.getDictType() != null && !query.getDictType().isEmpty()) qw.like("dict_type", query.getDictType());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    // 时间区间按业务时区→UTC 转换（右闭、单边可用、DST 安全，对齐 NestJS bizDateRangeWhere）
    com.qadmin.common.BizDateRange.apply(qw, "create_time", query.getBeginTime(), query.getEndTime());
    qw.orderByAsc("create_time");
    Page<DictType> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<DictType> result = dictTypeMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 通过字典类型查询（排除自身，对齐 findByDictType）
  public DictType findByDictType(String dictType, Integer dictId) {
    QueryWrapper<DictType> qw = new QueryWrapper<>();
    qw.eq("dict_type", dictType);
    if (dictId != null) qw.ne("dict_id", dictId);
    return dictTypeMapper.selectOne(qw);
  }

  // 通过字典 id 数组删除（有字典值则拒绝，对齐 deleteByDictIdArr）
  public void deleteByDictIdArr(List<Integer> dictIdArr) {
    if (dictIdArr == null || dictIdArr.isEmpty()) return;
    List<Integer> errorList = new ArrayList<>();
    for (Integer dictId : dictIdArr) {
      DictType dictType = dictTypeMapper.selectById(dictId);
      if (dictType == null) continue;
      QueryWrapper<DictData> dataQw = new QueryWrapper<>();
      dataQw.eq("dict_type_dict_id", dictId);
      Long count = dictDataMapper.selectCount(dataQw);
      if (count != null && count > 0) errorList.add(dictId);
    }
    if (!errorList.isEmpty()) {
      List<String> idStrs = new ArrayList<>();
      for (Integer id : errorList) idStrs.add(String.valueOf(id));
      throw new ApiException("字典编号为" + String.join("、", idStrs) + "的字典存在字典值，请先删除字典值");
    }
    dictTypeMapper.deleteByIds(dictIdArr);
  }

  // 通过 id 查字典类型（对齐 findDictTypeById）
  public DictType findDictTypeById(Integer dictId) {
    return dictTypeMapper.selectById(dictId);
  }

  // ========== 字典数据 ==========

  // 通过 dictType 获取字典数据（排除停用，read-through L2 缓存，对齐 getDictDataByDictType）
  public List<DictData> getDictDataByDictType(String dictType) {
    String cached = redis.get(SysRedisKeys.sysDict(dictType));
    if (cached != null) {
      try {
        return mapper.readValue(cached, new TypeReference<List<DictData>>() {});
      } catch (Exception e) {
        // 缓存反序列化失败：打印堆栈后回退 DB 重建
        log.error("dict cache decode failed dictType={}", dictType, e);
      }
    }
    // 字典类型须启用（status=0）且匹配；字典数据须启用，按 dict_sort 排序
    DictType type = findEnabledByDictType(dictType);
    List<DictData> list;
    if (type == null) {
      list = new ArrayList<>();
    } else {
      QueryWrapper<DictData> qw = new QueryWrapper<>();
      qw.eq("dict_type_dict_id", type.getDictId()).eq("status", "0").orderByAsc("dict_sort");
      list = dictDataMapper.selectList(qw);
    }
    try {
      redis.set(SysRedisKeys.sysDict(dictType), mapper.writeValueAsString(list));
    } catch (Exception e) {
      // 写缓存失败不影响返回，打印堆栈后忽略
      log.warn("dict cache write failed dictType={}", dictType, e);
    }
    return list;
  }

  // 查启用的字典类型（status=0）
  private DictType findEnabledByDictType(String dictType) {
    QueryWrapper<DictType> qw = new QueryWrapper<>();
    qw.eq("dict_type", dictType).eq("status", "0");
    return dictTypeMapper.selectOne(qw);
  }

  // 清除字典缓存（SCAN+DEL，对齐 refreshCache）
  public void refreshCache() {
    List<String> keys = redis.scan(SysRedisKeys.SYS_DICT_PATTERN, 100);
    redis.delete(keys);
  }

  // 字典数据分页列表（对齐 dictDataList，dict_sort 升序、create_time 升序）
  public PageTable dictDataList(DictDto.ReqDictDataList query) {
    DictType type = findByDictType(query.getDictType(), null);
    if (type == null) return new PageTable(new ArrayList<>(), 0);
    QueryWrapper<DictData> qw = new QueryWrapper<>();
    qw.eq("dict_type_dict_id", type.getDictId());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    if (query.getDictLabel() != null && !query.getDictLabel().isEmpty()) qw.like("dict_label", query.getDictLabel());
    qw.orderByAsc("dict_sort").orderByAsc("create_time");
    Page<DictData> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<DictData> result = dictDataMapper.selectPage(page, qw);
    // 回填 dictType 字符串（前端列表展示）
    for (DictData d : result.getRecords()) d.setDictType(query.getDictType());
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 新增或编辑字典数据（对齐 addOrUpdateDictData，键值唯一校验）
  public void addOrUpdateDictData(DictDto.ReqSaveDictData dto, String userName) {
    DictData dup = getDictDataByTypeOrValue(dto.getDictType(), dto.getDictValue(), dto.getDictCode());
    if (dup != null) throw new ApiException("该数据键值已存在，请更换");
    DictType type = findByDictType(dto.getDictType(), null);
    if (type == null) throw new ApiException("字典类型不存在");
    DictData dictData = new DictData();
    dictData.setDictSort(dto.getDictSort());
    dictData.setDictLabel(dto.getDictLabel());
    dictData.setDictValue(dto.getDictValue());
    dictData.setCssClass(dto.getCssClass());
    dictData.setListClass(dto.getListClass());
    dictData.setIsDefault(dto.getIsDefault());
    dictData.setStatus(dto.getStatus());
    dictData.setRemark(dto.getRemark());
    dictData.setDictTypeDictId(type.getDictId());
    if (dto.getDictCode() != null) {
      dictData.setDictCode(dto.getDictCode());
      dictData.setUpdateBy(userName);
      dictData.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
      dictDataMapper.updateById(dictData);
    } else {
      dictData.setCreateBy(userName);
      dictData.setUpdateBy(userName);
      dictDataMapper.insert(dictData);
    }
  }

  // 通过 dictCode 查字典数据（回显，挂 dictType 字符串，对齐 findDictDataById）
  public DictData findDictDataById(Integer dictCode) {
    DictData dictData = dictDataMapper.selectById(dictCode);
    if (dictData == null) return null;
    if (dictData.getDictTypeDictId() != null) {
      DictType type = dictTypeMapper.selectById(dictData.getDictTypeDictId());
      if (type != null) dictData.setDictType(type.getDictType());
    }
    return dictData;
  }

  // 删除字典数据（物理删，批量，对齐 deleteDictDataByids）
  public void deleteDictDataByids(List<Integer> dictDataArr) {
    if (dictDataArr == null || dictDataArr.isEmpty()) return;
    dictDataMapper.deleteByIds(dictDataArr);
  }

  // 通过字典类型和键值查数据（排除指定 dictCode，对齐 getDictDataByTypeOrValue）
  public DictData getDictDataByTypeOrValue(String dictType, String dictValue, Integer dictCode) {
    DictType type = findByDictType(dictType, null);
    if (type == null) return null;
    QueryWrapper<DictData> qw = new QueryWrapper<>();
    qw.eq("dict_type_dict_id", type.getDictId()).eq("dict_value", dictValue);
    if (dictCode != null) qw.ne("dict_data", dictCode);
    qw.last("LIMIT 1");
    return dictDataMapper.selectOne(qw);
  }

}
