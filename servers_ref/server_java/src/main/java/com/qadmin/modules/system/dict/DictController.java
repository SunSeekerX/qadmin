package com.qadmin.modules.system.dict;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.ApiException;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.Keep;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.dict.dto.DictDto;
import com.qadmin.modules.system.dict.entity.DictData;
import com.qadmin.modules.system.dict.entity.DictType;
import com.qadmin.modules.system.dict.excel.DictExcelUtil;
import jakarta.servlet.http.HttpServletResponse;
import jakarta.validation.Valid;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// 字典管理控制器（对齐 NestJS dict.controller.ts + server_go /system/dict）
// 路由顺序：固定路径（optionselect/refreshCache/list/data/type）必须声明在 :typeId / :dictCode 通配前
@RestController
@RequestMapping("system/dict")
public class DictController {

  private final DictService dictService;

  public DictController(DictService dictService) {
    this.dictService = dictService;
  }

  // ========== 字典类型 ==========

  // 分页查询字典类型列表
  @GetMapping("/type/list")
  @RequiresPermissions("system:dict:query")
  public PageTable typeList(@ModelAttribute DictDto.ReqDictTypeList query,
                            @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                            @RequestParam(value = "params[endTime]", required = false) String endTime) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    return dictService.typeList(query);
  }

  // 字典类型下拉（全量，对齐 optionselect 返回 rows）
  @GetMapping("/type/optionselect")
  @RequiresPermissions("system:dict:query")
  public DataObj<List<?>> getOptionselect() {
    DictDto.ReqDictTypeList query = new DictDto.ReqDictTypeList();
    query.setPageSize(10000L);
    PageTable table = dictService.typeList(query);
    return DataObj.create(table.getRows());
  }

  // 刷新字典缓存（SCAN+DEL）
  @DeleteMapping("/type/refreshCache")
  @RequiresPermissions("system:dict:remove")
  public Object refreshCache() {
    dictService.refreshCache();
    return com.qadmin.common.Ok.success();
  }

  // 导出字典类型（Excel，status 用 sys_normal_disable 字典翻译）
  @PostMapping("/type/export")
  @RepeatSubmit
  @RequiresPermissions("system:dict:export")
  @Keep
  public void exportTypes(@ModelAttribute DictDto.ReqDictTypeList query, HttpServletResponse response) {
    PageTable table = dictService.typeList(query);
    @SuppressWarnings("unchecked")
    List<DictType> rows = (List<DictType>) table.getRows();
    DictExcelUtil.exportTypes(response, rows, dictService.getDictDataByDictType("sys_normal_disable"));
  }

  // 通过 id 查字典类型（编辑回显）。须声明在固定路径之后
  @GetMapping("/type/{typeId}")
  @RequiresPermissions("system:dict:query")
  public DataObj<DictType> oneDictType(@PathVariable Integer typeId) {
    return DataObj.create(dictService.findDictTypeById(typeId));
  }

  // 新增字典类型
  @PostMapping("/type")
  @RepeatSubmit
  @RequiresPermissions("system:dict:add")
  public Object addType(@Valid @RequestBody DictDto.ReqSaveDictType dto) {
    dto.setDictId(null);
    dictService.addOrUpdateType(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑字典类型
  @PutMapping("/type")
  @RepeatSubmit
  @RequiresPermissions("system:dict:edit")
  public Object updateType(@Valid @RequestBody DictDto.ReqSaveDictType dto) {
    dictService.addOrUpdateType(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除字典类型（批量，逗号串）
  @DeleteMapping("/type/{typeIds}")
  @RequiresPermissions("system:dict:remove")
  public Object deleteDictType(@PathVariable String typeIds) {
    dictService.deleteByDictIdArr(splitIds(typeIds));
    return com.qadmin.common.Ok.success();
  }

  // ========== 字典数据 ==========

  // 分页查询字典数据列表
  @GetMapping("/data/list")
  @RequiresPermissions("system:dict:query")
  public PageTable dictDataList(@ModelAttribute DictDto.ReqDictDataList query) {
    return dictService.dictDataList(query);
  }

  // 通过字典类型查询字典数据（排除停用）。useDict 全站通用，仅需登录、不挂权限（对齐 NestJS：低权限用户下拉/标签渲染需用到）
  @GetMapping("/data/type/{dictType}")
  public DataObj<List<DictData>> dictDataByDictType(@PathVariable String dictType) {
    return DataObj.create(dictService.getDictDataByDictType(dictType));
  }

  // 导出字典数据（Excel，status 用 sys_normal_disable 字典翻译）
  @PostMapping("/data/export")
  @RepeatSubmit
  @RequiresPermissions("system:dict:export")
  @Keep
  public void exportData(@ModelAttribute DictDto.ReqDictDataList query, HttpServletResponse response) {
    PageTable table = dictService.dictDataList(query);
    @SuppressWarnings("unchecked")
    List<DictData> rows = (List<DictData>) table.getRows();
    DictExcelUtil.exportData(response, rows, dictService.getDictDataByDictType("sys_normal_disable"));
  }

  // 通过 dictCode 查字典数据（编辑回显）。须声明在固定路径之后
  @GetMapping("/data/{dictCode}")
  @RequiresPermissions("system:dict:query")
  public DataObj<DictData> oneDictData(@PathVariable Integer dictCode) {
    return DataObj.create(dictService.findDictDataById(dictCode));
  }

  // 新增字典数据
  @PostMapping("/data")
  @RepeatSubmit
  @RequiresPermissions("system:dict:add")
  public Object addDictData(@RequestBody DictDto.ReqSaveDictData dto) {
    dto.setDictCode(null);
    DictData dup = dictService.getDictDataByTypeOrValue(dto.getDictType(), dto.getDictValue(), null);
    if (dup != null) throw new ApiException("该数据键值已存在，请更换");
    dictService.addOrUpdateDictData(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑字典数据
  @PutMapping("/data")
  @RepeatSubmit
  @RequiresPermissions("system:dict:edit")
  public Object updateDictData(@RequestBody DictDto.ReqSaveDictData dto) {
    dictService.addOrUpdateDictData(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除字典数据（批量，逗号串）
  @DeleteMapping("/data/{dictDatas}")
  @RequiresPermissions("system:dict:remove")
  public Object deleteDictData(@PathVariable String dictDatas) {
    dictService.deleteDictDataByids(splitIds(dictDatas));
    return com.qadmin.common.Ok.success();
  }

  // 逗号串 → id 列表
  private List<Integer> splitIds(String ids) {
    List<Integer> list = new ArrayList<>();
    if (ids == null || ids.isEmpty()) return list;
    for (String s : ids.split(",")) {
      String t = s.trim();
      if (!t.isEmpty()) list.add(Integer.valueOf(t));
    }
    return list;
  }
}
