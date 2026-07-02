package com.qadmin.modules.system.menu;

import java.time.LocalDateTime;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.qadmin.common.ApiException;
import com.qadmin.common.TenantContext;
import com.qadmin.common.TreeUtil;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.system.menu.dto.MenuDto;
import com.qadmin.modules.system.menu.dto.Router;
import com.qadmin.modules.system.menu.entity.Menu;
import com.qadmin.modules.system.menu.mapper.MenuMapper;
import com.qadmin.modules.system.role.mapper.RoleMapper;
import com.qadmin.modules.system.tenant.TenantService;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

// 菜单领域服务（对齐 NestJS menu.service.ts）。关联中间表全程序化查
@Service
public class MenuService {

  private final MenuMapper menuMapper;
  private final TenantService tenantService;
  private final AppProperties props;
  // 用于跨租户校验：role 受租户过滤，外租户 roleId selectById 返 null
  private final RoleMapper roleMapper;
  private final RedisService redis;

  public MenuService(MenuMapper menuMapper, TenantService tenantService, AppProperties props,
                     RoleMapper roleMapper, RedisService redis) {
    this.menuMapper = menuMapper;
    this.tenantService = tenantService;
    this.props = props;
    this.roleMapper = roleMapper;
    this.redis = redis;
  }

  // 根据角色 id 列表查所有权限标识（对齐 getAllPermissionsByRoles）
  public List<String> getAllPermissionsByRoles(List<Integer> roleIds) {
    if (roleIds == null || roleIds.isEmpty()) return new ArrayList<>();
    return menuMapper.selectPermsByRoleIds(roleIds);
  }

  // 根据是否超管 + 角色 id 查前端路由树（对齐 getMenuList + buildMenus）
  public List<Router> getMenuList(boolean isAdmin, List<Integer> roleIds) {
    List<Menu> menuList = isAdmin
        ? menuMapper.selectRouterMenusForAdmin()
        : menuMapper.selectRouterMenusForRoles(roleIds);
    // 扁平 → 树（按 menuId/parentId），handleTree 返回 Map 形式不便，这里直接用 Menu 自挂 children
    List<Menu> tree = buildMenuTree(menuList);
    // 对齐 NestJS：parentId==0 的顶层按 menuType 包 Layout 容器或直接挂
    List<Menu> menuTreeList = new ArrayList<>();
    for (Menu item : tree) {
      if (item.getParentId() != null && item.getParentId() == 0) {
        if ("C".equals(item.getMenuType())) {
          // C 类型顶层菜单：包一层 Layout 容器
          Menu wrapper = new Menu();
          wrapper.setComponent("Layout");
          wrapper.setPath("/");
          wrapper.setVisible("0");
          wrapper.setMenuType("M");
          wrapper.setIsFrame(1);
          wrapper.setChildren(new ArrayList<>(List.of(item)));
          menuTreeList.add(wrapper);
        } else {
          item.setPath("/" + item.getPath());
          menuTreeList.add(item);
        }
      }
    }
    return createRouterTree(menuTreeList);
  }

  // 扁平菜单列表 → 树（按 parentId 挂 children，保持 order_num 顺序）
  private List<Menu> buildMenuTree(List<Menu> list) {
    Map<Integer, List<Menu>> childrenMap = new HashMap<>();
    Map<Integer, Menu> idMap = new HashMap<>();
    for (Menu m : list) {
      int pid = m.getParentId() == null ? 0 : m.getParentId();
      childrenMap.computeIfAbsent(pid, k -> new ArrayList<>()).add(m);
      idMap.put(m.getMenuId(), m);
    }
    List<Menu> roots = new ArrayList<>();
    for (Menu m : list) {
      int pid = m.getParentId() == null ? 0 : m.getParentId();
      if (!idMap.containsKey(pid)) {
        // 父不在结果集 → 视为顶层（parentId 标准化为 0，便于后续判定）
        m.setParentId(0);
        roots.add(m);
      }
    }
    for (Menu r : roots) attachChildren(r, childrenMap);
    return roots;
  }

  private void attachChildren(Menu node, Map<Integer, List<Menu>> childrenMap) {
    List<Menu> children = childrenMap.get(node.getMenuId());
    if (children != null) {
      node.setChildren(children);
      for (Menu c : children) attachChildren(c, childrenMap);
    }
  }

  // 生成路由树（对齐 createRouterTree）
  private List<Router> createRouterTree(List<Menu> menus) {
    List<Router> routerList = new ArrayList<>();
    for (Menu item : menus) {
      Router router = new Router();
      String upper = firstToUpper(item.getPath());
      if (!upper.isEmpty()) router.setName(upper);
      router.setHidden(!"0".equals(item.getVisible()));
      Integer frame = item.getIsFrame();
      if ("M".equals(item.getMenuType()) && frame != null && frame == 1) {
        router.setRedirect("noRedirect");
      }
      if ("M".equals(item.getMenuType())) {
        router.setComponent(item.getPath() != null && item.getPath().contains("/") ? "Layout" : "ParentView");
        router.setAlwaysShow(true);
      } else {
        router.setComponent(item.getComponent());
      }
      router.setPath(item.getPath());
      String link = (frame != null && frame == 0) ? item.getComponent() : null;
      boolean noCache = !(item.getIsCache() != null && item.getIsCache() == 0);
      router.setMeta(new Router.Meta(item.getMenuName(), item.getIcon(), noCache, link));
      if (item.getChildren() != null && !item.getChildren().isEmpty()) {
        router.setChildren(createRouterTree(item.getChildren()));
      }
      routerList.add(router);
    }
    return routerList;
  }

  // path 首字母大写（对齐 firstToUpper）
  private String firstToUpper(String pathStr) {
    if (pathStr == null) return "";
    String str = pathStr.replace("/", "").trim();
    if (str.isEmpty()) return "";
    return Character.toUpperCase(str.charAt(0)) + str.substring(1).toLowerCase();
  }

  // ========== 菜单 CRUD（对齐 menu.controller.ts） ==========

  // 列表查询（对齐 list，返回扁平行带 parentId）
  public List<Map<String, Object>> list(MenuDto.ReqMenuList query) {
    QueryWrapper<Menu> qw = new QueryWrapper<>();
    if (query.getMenuName() != null && !query.getMenuName().isEmpty()) qw.like("menu_name", query.getMenuName());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("order_num").orderByAsc("create_time");
    List<Menu> menus = menuMapper.selectList(qw);
    List<Map<String, Object>> rows = new ArrayList<>();
    for (Menu m : menus) rows.add(toListRow(m));
    return rows;
  }

  private Map<String, Object> toListRow(Menu m) {
    Map<String, Object> row = new LinkedHashMap<>();
    row.put("menuId", m.getMenuId());
    row.put("createTime", m.getCreateTime());
    row.put("menuName", m.getMenuName());
    row.put("orderNum", m.getOrderNum());
    row.put("status", m.getStatus());
    row.put("perms", m.getPerms());
    row.put("icon", m.getIcon());
    row.put("component", m.getComponent());
    row.put("menuType", m.getMenuType());
    row.put("parentId", m.getParentId() == null ? 0 : m.getParentId());
    return row;
  }

  // 通过 id 查菜单原始数据（对齐 findRawById），带 parentId/isFrame/isCache/visible/path/query
  public Map<String, Object> findRawById(Integer menuId) {
    Menu m = menuMapper.selectById(menuId);
    if (m == null) return null;
    Map<String, Object> row = toListRow(m);
    row.put("isFrame", m.getIsFrame());
    row.put("isCache", m.getIsCache());
    row.put("visible", m.getVisible());
    row.put("path", m.getPath());
    row.put("query", m.getQuery());
    return row;
  }

  // 查询除自己及子树外的菜单（对齐 outList，按 mpath 排除）
  public List<Map<String, Object>> outList(Integer menuId) {
    QueryWrapper<Menu> qw = new QueryWrapper<>();
    qw.apply("CONCAT('.', mpath) NOT LIKE {0}", "%." + menuId + ".%");
    List<Menu> menus = menuMapper.selectList(qw);
    List<Map<String, Object>> rows = new ArrayList<>();
    for (Menu m : menus) rows.add(toListRow(m));
    return rows;
  }

  // 菜单树结构（对齐 treeselect，id/label/parentId/children）
  // 租户管理员只见套餐内菜单（保留含套餐菜单的祖先节点）；系统租户/关闭多租户不裁剪
  public List<Map<String, Object>> treeselect() {
    QueryWrapper<Menu> qw = new QueryWrapper<>();
    qw.orderByAsc("order_num");
    List<Menu> menus = menuMapper.selectList(qw);
    List<Map<String, Object>> flat = new ArrayList<>();
    for (Menu m : menus) {
      Map<String, Object> node = new LinkedHashMap<>();
      node.put("id", m.getMenuId());
      node.put("label", m.getMenuName());
      node.put("parentId", m.getParentId());
      flat.add(node);
    }
    List<Map<String, Object>> tree = TreeUtil.handleTree(flat, "id", "parentId", "children");
    List<Integer> allowed = currentTenantAllowedMenuIds();
    return allowed == null ? tree : pruneTree(tree, new HashSet<>(allowed));
  }

  // 当前租户套餐可用菜单编号；系统租户(0)/忽略/关闭返回 null=不限（对齐 currentTenantAllowedMenuIds）
  private List<Integer> currentTenantAllowedMenuIds() {
    if (TenantContext.isIgnore() || !props.isTenantEnable()) return null;
    Integer tenantId = TenantContext.get();
    if (tenantId == null || tenantId == 0) return null;
    return tenantService.getTenantAllowedMenuIds(tenantId);
  }

  // 按允许集裁剪菜单树：节点自身在集合内或有保留子节点则保留（对齐 pruneTree）
  @SuppressWarnings("unchecked")
  private List<Map<String, Object>> pruneTree(List<Map<String, Object>> nodes, Set<Integer> allowed) {
    List<Map<String, Object>> result = new ArrayList<>();
    for (Map<String, Object> node : nodes) {
      Object childrenObj = node.get("children");
      List<Map<String, Object>> children = childrenObj == null
          ? new ArrayList<>()
          : pruneTree((List<Map<String, Object>>) childrenObj, allowed);
      Integer id = (Integer) node.get("id");
      if (allowed.contains(id) || !children.isEmpty()) {
        node.put("children", children);
        result.add(node);
      }
    }
    return result;
  }

  // 角色已勾选菜单 id（对齐 getCheckedKeys，含父子联动剔除父级）
  public List<Integer> getCheckedKeys(Integer roleId) {
    // 跨租户防护：角色不属于当前租户(租户过滤 selectById 返 null)则不返回其勾选菜单，防外租户 roleId 探测
    if (roleMapper.selectById(roleId) == null) return new ArrayList<>();
    List<Map<String, Object>> rows = menuMapper.selectCheckedMenu(roleId);
    if (rows.isEmpty()) return new ArrayList<>();
    Object strictlyObj = rows.get(0).get("menuCheckStrictly");
    boolean strictly = strictlyObj != null && !"0".equals(String.valueOf(strictlyObj)) && !"false".equals(String.valueOf(strictlyObj));
    List<Integer> result = new ArrayList<>();
    for (Map<String, Object> row : rows) {
      Integer menuId = ((Number) row.get("menuId")).intValue();
      if (strictly) {
        // 父子联动：剔除"是其他选中节点祖先"的菜单（其 mpath 被别的菜单包含）
        boolean isAncestor = false;
        for (Map<String, Object> sub : rows) {
          Integer subId = ((Number) sub.get("menuId")).intValue();
          String subMpath = (String) sub.get("mpath");
          if (!menuId.equals(subId) && subMpath != null && ("." + subMpath).contains("." + menuId + ".")) {
            isAncestor = true;
            break;
          }
        }
        if (isAncestor) continue;
      }
      result.add(menuId);
    }
    return result;
  }

  // 通过 id 查子菜单（删除前校验）
  public List<Menu> findChildrenByParentId(Integer parentId) {
    QueryWrapper<Menu> qw = new QueryWrapper<>();
    qw.eq("parent_menu_id", parentId);
    return menuMapper.selectList(qw);
  }

  // 新增或编辑菜单（对齐 addOrUpdate），维护 mpath 物化路径；改父级级联刷新子孙 mpath，事务原子
  @Transactional
  public void addOrUpdate(MenuDto.ReqSaveMenu dto, String userName) {
    Menu menu = new Menu();
    menu.setMenuName(dto.getMenuName());
    menu.setOrderNum(dto.getOrderNum());
    menu.setPath(dto.getPath());
    menu.setComponent(dto.getComponent());
    menu.setQuery(dto.getQuery());
    menu.setIsFrame(dto.getIsFrame());
    menu.setIsCache(dto.getIsCache());
    menu.setMenuType(dto.getMenuType());
    menu.setVisible(dto.getVisible());
    menu.setStatus(dto.getStatus());
    menu.setPerms(dto.getPerms());
    menu.setIcon(dto.getIcon());
    menu.setRemark(dto.getRemark());
    Integer parentId = dto.getParentId();
    menu.setParentId(parentId == null ? null : (parentId == 0 ? null : parentId));

    // 计算父 mpath 前缀（materialized-path）
    String parentMpath = "";
    if (parentId != null && parentId != 0) {
      Menu parent = menuMapper.selectById(parentId);
      if (parent == null) throw new ApiException("父菜单不存在");
      parentMpath = parent.getMpath() == null ? "" : parent.getMpath();
    }

    if (dto.getMenuId() != null) {
      // 禁止挂到自身或其子孙下（父 mpath 含自身 id 段即成环）
      if (parentId != null && parentId != 0 && ("." + parentMpath).contains("." + dto.getMenuId() + ".")) {
        throw new ApiException("不能将菜单挂载到自身或其子菜单下");
      }
      Menu existing = menuMapper.selectById(dto.getMenuId());
      String oldMpath = existing == null ? null : existing.getMpath();
      String newMpath = parentMpath + dto.getMenuId() + ".";
      menu.setMenuId(dto.getMenuId());
      menu.setMpath(newMpath);
      menu.setUpdateBy(userName);
      menu.setUpdateTime(LocalDateTime.now(java.time.ZoneOffset.UTC));
      menuMapper.updateById(menu);
      // 改父级时同步刷新所有子孙的 mpath 前缀
      if (oldMpath != null && !oldMpath.equals(newMpath)) {
        menuMapper.refreshDescendantMpath(oldMpath, newMpath, oldMpath + "%", dto.getMenuId());
      }
      // 编辑菜单(perms/状态等)影响已分配该菜单的角色，失效相关用户登录态；新增菜单无关联角色
      SysRedisKeys.clearUserSessionCacheBatch(redis, menuMapper.selectUserIdsByMenuId(dto.getMenuId()));
    } else {
      menu.setCreateBy(userName);
      menu.setUpdateBy(userName);
      menuMapper.insert(menu);
      // 自增主键回填后补 mpath
      menu.setMpath(parentMpath + menu.getMenuId() + ".");
      menuMapper.updateById(menu);
    }
  }

  // 删除菜单（先解绑角色关联再物理删，对齐 delete）
  @Transactional
  public void delete(Integer menuId) {
    // 删除前先取受影响用户，删后失效其登录态
    List<Integer> affectedUserIds = menuMapper.selectUserIdsByMenuId(menuId);
    // 解绑该菜单的角色关联，避免 menu_id 复用时错误授权
    menuMapper.deleteRoleMenuByMenuId(menuId);
    menuMapper.deleteById(menuId);
    SysRedisKeys.clearUserSessionCacheBatch(redis, affectedUserIds);
  }
}
