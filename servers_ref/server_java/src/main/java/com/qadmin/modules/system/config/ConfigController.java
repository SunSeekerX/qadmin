package com.qadmin.modules.system.config;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.Keep;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.config.dto.ConfigDto;
import com.qadmin.modules.system.config.entity.Config;
import com.qadmin.modules.system.config.excel.ConfigExcelUtil;
import com.qadmin.modules.system.dict.DictService;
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

// 参数配置控制器（对齐 NestJS sys-config.controller.ts + server_go /system/config）
// 路由顺序：固定路径（list/configKey/refreshCache/export）必须声明在 :configId / :configIds 通配前
@RestController
@RequestMapping("system/config")
public class ConfigController {

  private final ConfigService configService;
  private final DictService dictService;

  public ConfigController(ConfigService configService, DictService dictService) {
    this.configService = configService;
    this.dictService = dictService;
  }

  // 分页查询参数列表
  @GetMapping("/list")
  @RequiresPermissions("system:config:query")
  public PageTable list(@ModelAttribute ConfigDto.ReqConfigList query,
                        @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                        @RequestParam(value = "params[endTime]", required = false) String endTime) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    return configService.list(query);
  }

  // 通过 configKey 查参数值（L2 缓存，详情返回 value 字符串）
  @GetMapping("/configKey/{configKey}")
  @RequiresPermissions("system:config:query")
  public DataObj<String> oneByConfigKey(@PathVariable String configKey) {
    return DataObj.create(configService.lazyFindByConfigKey(configKey));
  }

  // 清除参数缓存（SCAN+DEL）
  @DeleteMapping("/refreshCache")
  @RequiresPermissions("system:config:remove")
  public Object refreshCache() {
    configService.refreshCache();
    return com.qadmin.common.Ok.success();
  }

  // 导出参数（Excel，config_type 用 sys_yes_no 字典翻译为中文标签，对齐 NestJS）
  @PostMapping("/export")
  @RepeatSubmit
  @RequiresPermissions("system:config:export")
  @Keep
  public void export(@ModelAttribute ConfigDto.ReqConfigList query, HttpServletResponse response) {
    PageTable table = configService.list(query);
    @SuppressWarnings("unchecked")
    List<Config> rows = (List<Config>) table.getRows();
    ConfigExcelUtil.export(response, rows, dictService.getDictDataByDictType("sys_yes_no"));
  }

  // 通过 id 查参数（编辑回显）。须声明在固定路径之后
  @GetMapping("/{configId}")
  @RequiresPermissions("system:config:query")
  public DataObj<Config> one(@PathVariable Integer configId) {
    return DataObj.create(configService.findById(configId));
  }

  // 新增参数
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:config:add")
  public Object add(@Valid @RequestBody ConfigDto.ReqSaveConfig dto) {
    dto.setConfigId(null);
    configService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑参数
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:config:edit")
  public Object update(@Valid @RequestBody ConfigDto.ReqSaveConfig dto) {
    configService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除参数（批量，逗号串）
  @DeleteMapping("/{configIds}")
  @RequiresPermissions("system:config:remove")
  public Object delete(@PathVariable String configIds) {
    configService.delete(splitIds(configIds));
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
