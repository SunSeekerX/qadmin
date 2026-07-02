package com.qadmin.modules.system.menu;

import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.common.ApiException;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.menu.dto.MenuDto;
import com.qadmin.modules.system.menu.entity.Menu;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

// 菜单管理控制器（对齐 NestJS menu.controller.ts + server_go /system/menu）
@RestController
@RequestMapping("system/menu")
public class MenuController {

  private final MenuService menuService;

  public MenuController(MenuService menuService) {
    this.menuService = menuService;
  }

  // 菜单列表
  @GetMapping("/list")
  @RequiresPermissions("system:menu:query")
  public DataObj<List<Map<String, Object>>> list(@ModelAttribute MenuDto.ReqMenuList query) {
    return DataObj.create(menuService.list(query));
  }

  // 菜单树结构（角色分配菜单/租户套餐选菜单对话框也调用，多权限 OR）
  @GetMapping("/treeselect")
  @RequiresPermissions({"system:menu:query", "system:role:query", "system:tenant:add", "system:tenant:edit"})
  public DataObj<List<Map<String, Object>>> treeselect() {
    return DataObj.create(menuService.treeselect());
  }

  // 角色已勾选菜单树（roleMenuTreeselect）。须用 DataObj 包装，前端读 res.data.menus / res.data.checkedKeys
  @GetMapping("/roleMenuTreeselect/{roleId}")
  @RequiresPermissions({"system:role:query", "system:menu:query"})
  public DataObj<Map<String, Object>> roleMenuTreeselect(@PathVariable Integer roleId) {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("menus", menuService.treeselect());
    result.put("checkedKeys", menuService.getCheckedKeys(roleId));
    return DataObj.create(result);
  }

  // 查询除自己及子树外的菜单
  @GetMapping("/list/exclude/{menuId}")
  @RequiresPermissions("system:menu:query")
  public DataObj<List<Map<String, Object>>> outList(@PathVariable Integer menuId) {
    return DataObj.create(menuService.outList(menuId));
  }

  // 新增菜单
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:menu:add")
  public Object add(@RequestBody MenuDto.ReqSaveMenu dto) {
    dto.setMenuId(null);
    menuService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑菜单
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:menu:edit")
  public Object update(@RequestBody MenuDto.ReqSaveMenu dto) {
    menuService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除菜单（有子菜单则拒绝）
  @DeleteMapping("/{menuId}")
  @RequiresPermissions("system:menu:remove")
  public Object delete(@PathVariable Integer menuId) {
    List<Menu> children = menuService.findChildrenByParentId(menuId);
    if (children != null && !children.isEmpty()) throw new ApiException("该菜单下还存在其他菜单，无法删除");
    menuService.delete(menuId);
    return com.qadmin.common.Ok.success();
  }

  // 通过 id 查菜单（编辑回显）。须声明在固定路径之后
  @GetMapping("/{menuId}")
  @RequiresPermissions("system:menu:query")
  public DataObj<Map<String, Object>> one(@PathVariable Integer menuId) {
    return DataObj.create(menuService.findRawById(menuId));
  }
}
