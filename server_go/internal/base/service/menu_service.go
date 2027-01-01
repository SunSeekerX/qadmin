package service

import (
	"context"
	"fmt"
	"strconv"
	"strings"
	"time"

	"gorm.io/gorm"

	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
)

// ptrStr 返回字符串指针
func ptrStr(s string) *string { return &s }

// derefStr 解引用字符串指针，nil 返回空字符串
func derefStr(s *string) string {
	if s == nil {
		return ""
	}
	return *s
}

type MenuService struct {
	DB *gorm.DB
}

var menuLog = logger.Named("MenuService")

func NewMenuService(db *gorm.DB) *MenuService {
	return &MenuService{DB: db}
}

// RouterVO 前端路由对象（对齐 NestJS SysRouter）
type RouterVO struct {
	Name       string      `json:"name,omitempty"`
	Path       string      `json:"path"`
	Hidden     bool        `json:"hidden"`
	Redirect   string      `json:"redirect,omitempty"`
	Component  string      `json:"component,omitempty"`
	AlwaysShow bool        `json:"alwaysShow,omitempty"`
	Query      string      `json:"query,omitempty"`
	Meta       RouterMeta  `json:"meta"`
	Children   []*RouterVO `json:"children,omitempty"`
}

type RouterMeta struct {
	Title   string  `json:"title"`
	Icon    string  `json:"icon"`
	NoCache bool    `json:"noCache"`
	Link    *string `json:"link"`
}

// menuNode 菜单树中间节点
type menuNode struct {
	basemodel.SysMenu
	Children []*menuNode
}

const notExistsDisabledParent = `AND NOT EXISTS (
	SELECT 1 FROM sys_menu m2
	WHERE m2.status = '1'
	AND CONCAT('.', m.mpath) LIKE CONCAT('%.', m2.menu_id, '.%')
)`

// GetRoutersByUserID 获取用户菜单路由树（对齐 NestJS getMenuList + createRouterTree）
func (s *MenuService) GetRoutersByUserID(userID int) ([]*RouterVO, error) {
	var menus []basemodel.SysMenu

	var adminCount int64
	if err := s.DB.Raw(`
		SELECT COUNT(*) FROM sys_role r
		INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
		INNER JOIN sys_user u ON u.user_id = ur.user_id
		WHERE ur.user_id = ? AND u.tenant_id = 0 AND u.del_flag = '0'
		  AND r.tenant_id = 0 AND r.role_key = 'admin' AND r.status = '0' AND r.del_flag = '0'
	`, userID).Scan(&adminCount).Error; err != nil {
		return nil, err
	}
	isAdmin := adminCount > 0

	if isAdmin {
		if err := s.DB.Raw(`
			SELECT m.* FROM sys_menu m
			WHERE m.menu_type IN ('M', 'C') AND m.status = '0'
			` + notExistsDisabledParent + `
			ORDER BY m.parent_menu_id, m.order_num
		`).Scan(&menus).Error; err != nil {
			return nil, err
		}
	} else {
		if err := s.DB.Raw(`
			SELECT m.* FROM sys_menu m
			INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
			INNER JOIN sys_user_role ur ON ur.role_id = rm.role_id
			INNER JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag = '0'
			WHERE ur.user_id = ? AND m.menu_type IN ('M', 'C') AND m.status = '0'
			AND r.status = '0'
			`+notExistsDisabledParent+`
			GROUP BY m.menu_id
			ORDER BY m.parent_menu_id, m.order_num
		`, userID).Scan(&menus).Error; err != nil {
			return nil, err
		}
	}

	if len(menus) == 0 {
		return []*RouterVO{}, nil
	}

	// 构建原始菜单树
	tree := buildMenuTree(menus, 0)

	// 处理顶层菜单（对齐 NestJS getMenuList 中的顶层处理）
	var topLevel []*menuNode
	for _, node := range tree {
		// path 已带 / 视为绝对路径，否则补一个 /（兼容历史相对路径菜单）
		rawPath := node.Path
		absolutePath := rawPath
		if !strings.HasPrefix(rawPath, "/") {
			absolutePath = "/" + rawPath
		}
		if node.MenuType == "C" {
			// 顶层 C 类菜单包一层 Layout 壳，子节点用绝对路径
			node.Path = absolutePath
			wrapper := &menuNode{
				SysMenu: basemodel.SysMenu{
					Component: ptrStr("Layout"),
					Visible:   "0",
					Path:      "/",
					IsFrame:   "1",
				},
				Children: []*menuNode{node},
			}
			topLevel = append(topLevel, wrapper)
		} else {
			node.Path = absolutePath
			topLevel = append(topLevel, node)
		}
	}

	return createRouterTree(topLevel), nil
}

// buildMenuTree 将扁平菜单列表构建为树（O(n) map 索引）
func buildMenuTree(menus []basemodel.SysMenu, rootParentID int) []*menuNode {
	childMap := make(map[int][]*menuNode, len(menus))
	nodes := make([]*menuNode, len(menus))
	for i := range menus {
		nodes[i] = &menuNode{SysMenu: menus[i]}
		childMap[int(menus[i].ParentID)] = append(childMap[int(menus[i].ParentID)], nodes[i])
	}
	var build func(parentID int) []*menuNode
	build = func(parentID int) []*menuNode {
		children := childMap[parentID]
		for _, c := range children {
			c.Children = build(c.MenuID)
		}
		return children
	}
	return build(rootParentID)
}

// createRouterTree 将菜单树转换为前端路由树（对齐 NestJS createRouterTree）
func createRouterTree(nodes []*menuNode) []*RouterVO {
	var result []*RouterVO
	for _, node := range nodes {
		router := &RouterVO{
			Hidden: node.Visible == "1",
			Path:   node.Path,
			Meta: RouterMeta{
				Title:   node.MenuName,
				Icon:    node.Icon,
				NoCache: node.IsCache != "0",
			},
		}

		name := firstToUpper(node.Path)
		if name != "" {
			router.Name = name
		}

		if node.MenuType == "M" && node.IsFrame == "1" {
			router.Redirect = "noRedirect"
		}

		if node.MenuType == "M" {
			router.AlwaysShow = true
			if strings.Contains(node.Path, "/") {
				router.Component = "Layout"
			} else {
				router.Component = "ParentView"
			}
		} else {
			router.Component = derefStr(node.Component)
		}

		if node.IsFrame == "0" {
			router.Meta.Link = node.Component
		}

		if len(node.Children) > 0 {
			router.Children = createRouterTree(node.Children)
		}

		result = append(result, router)
	}
	return result
}

// firstToUpper 对齐 NestJS firstToUpper: 去掉 /，trim，全小写，首字母大写
func firstToUpper(pathStr string) string {
	s := strings.Replace(pathStr, "/", "", 1)
	s = strings.TrimSpace(s)
	if s == "" {
		return ""
	}
	s = strings.ToLower(s)
	return strings.ToUpper(s[:1]) + s[1:]
}

// ListMenus 获取菜单列表
func (s *MenuService) ListMenus(menuName, status string) ([]basemodel.SysMenu, error) {
	var menus []basemodel.SysMenu
	q := s.DB.Where("1=1")
	if menuName != "" {
		q = q.Where("menu_name LIKE ?", "%"+menuName+"%")
	}
	if status != "" {
		q = q.Where("status = ?", status)
	}
	err := q.Order("parent_menu_id, order_num").Find(&menus).Error
	return menus, err
}

// GetMenuByID 获取菜单详情
func (s *MenuService) GetMenuByID(menuID int) (*basemodel.SysMenu, error) {
	var menu basemodel.SysMenu
	err := s.DB.Where("menu_id = ?", menuID).First(&menu).Error
	return &menu, err
}

// ListMenusExclude 查询菜单列表，排除自身及子菜单（编辑上级菜单下拉用）
func (s *MenuService) ListMenusExclude(menuID int) ([]basemodel.SysMenu, error) {
	var allMenus []basemodel.SysMenu
	if err := s.DB.Order("parent_menu_id, order_num").Find(&allMenus).Error; err != nil {
		return nil, err
	}
	excludeSet := map[int]bool{menuID: true}
	changed := true
	for changed {
		changed = false
		for _, m := range allMenus {
			if !excludeSet[m.MenuID] && excludeSet[int(m.ParentID)] {
				excludeSet[m.MenuID] = true
				changed = true
			}
		}
	}
	var result []basemodel.SysMenu
	for _, m := range allMenus {
		if !excludeSet[m.MenuID] {
			result = append(result, m)
		}
	}
	return result, nil
}

// CreateMenu 创建菜单（对齐 NestJS addOrUpdate: 计算 mpath）
func (s *MenuService) CreateMenu(menu *basemodel.SysMenu) error {
	var parentMpath string
	if menu.ParentID > 0 {
		var parent basemodel.SysMenu
		if err := s.DB.Where("menu_id = ?", menu.ParentID).First(&parent).Error; err != nil {
			return fmt.Errorf("父菜单不存在")
		}
		parentMpath = parent.Mpath
	}
	return s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Create(menu).Error; err != nil {
			return err
		}
		newMpath := parentMpath + strconv.Itoa(menu.MenuID) + "."
		return tx.Table("sys_menu").Where("menu_id = ?", menu.MenuID).Update("mpath", newMpath).Error
	})
}

// UpdateMenu 更新菜单（对齐 NestJS addOrUpdate: mpath 级联 + 权限缓存失效）
func (s *MenuService) UpdateMenu(menu *basemodel.SysMenu) error {
	var existing basemodel.SysMenu
	if err := s.DB.Where("menu_id = ?", menu.MenuID).First(&existing).Error; err != nil {
		return fmt.Errorf("菜单不存在")
	}
	oldMpath := existing.Mpath
	oldPerms := existing.Perms
	oldStatus := existing.Status

	var parentMpath string
	if menu.ParentID > 0 {
		var parent basemodel.SysMenu
		if err := s.DB.Where("menu_id = ?", menu.ParentID).First(&parent).Error; err != nil {
			return fmt.Errorf("父菜单不存在")
		}
		parentMpath = parent.Mpath
		if strings.Contains("."+parentMpath, "."+strconv.Itoa(menu.MenuID)+".") {
			return fmt.Errorf("不能将菜单挂载到自身或其子菜单下")
		}
	}

	err := s.DB.Transaction(func(tx *gorm.DB) error {
		isFrame := menu.IsFrame
		if isFrame == "" {
			isFrame = "1"
		}
		isCache := menu.IsCache
		if isCache == "" {
			isCache = "0"
		}
		updates := map[string]interface{}{
			"menu_name":      menu.MenuName,
			"parent_menu_id": menu.ParentID,
			"order_num":      menu.OrderNum,
			"path":           menu.Path,
			"component":      menu.Component,
			"query":          menu.Query,
			"is_frame":       isFrame,
			"is_cache":       isCache,
			"menu_type":      menu.MenuType,
			"visible":        menu.Visible,
			"status":         menu.Status,
			"perms":          menu.Perms,
			"icon":           menu.Icon,
			"remark":         menu.Remark,
			"update_by":      menu.UpdateBy,
			"update_time":    time.Now().UTC(),
		}
		if err := tx.Model(&basemodel.SysMenu{}).Where("menu_id = ?", menu.MenuID).Updates(updates).Error; err != nil {
			return err
		}
		newMpath := parentMpath + strconv.Itoa(menu.MenuID) + "."
		if existing.Mpath != newMpath {
			if err := tx.Table("sys_menu").Where("menu_id = ?", menu.MenuID).Update("mpath", newMpath).Error; err != nil {
				return err
			}
			if oldMpath != "" {
				// 精确前缀替换（禁止 REPLACE 全局子串替换，防 1.21. 被误改为 9.1.29.1.）
				if err := tx.Exec("UPDATE sys_menu SET mpath = CONCAT(?, SUBSTRING(mpath, CHAR_LENGTH(?) + 1)) WHERE mpath LIKE ? AND menu_id != ?",
					newMpath, oldMpath, oldMpath+"%", menu.MenuID).Error; err != nil {
					return err
				}
			}
		}
		return nil
	})
	if err != nil {
		return err
	}

	newMpath := parentMpath + strconv.Itoa(menu.MenuID) + "."
	mpathChanged := oldMpath != "" && oldMpath != newMpath
	if oldPerms != menu.Perms || oldStatus != menu.Status || mpathChanged {
		var affectedUserIDs []int
		var affectedErr error
		if oldStatus != menu.Status || mpathChanged {
			affectedUserIDs, affectedErr = s.findAffectedUserIDsByMenuSubtree(menu.MenuID)
		} else {
			affectedUserIDs, affectedErr = s.findAffectedUserIDsByMenuID(menu.MenuID)
		}
		if affectedErr != nil {
			return affectedErr
		}
		s.clearPermissionCacheForUsers(affectedUserIDs)
	}
	return nil
}

// DeleteMenu 删除菜单（对齐 NestJS delete: 有子菜单禁止删除 + 解绑 role_menu + 权限缓存失效）
func (s *MenuService) DeleteMenu(menuID int) error {
	var childCount int64
	if err := s.DB.Model(&basemodel.SysMenu{}).Where("parent_menu_id = ?", menuID).Count(&childCount).Error; err != nil {
		return err
	}
	if childCount > 0 {
		return fmt.Errorf("该菜单下还存在其他菜单，无法删除")
	}
	affectedUserIDs, err := s.findAffectedUserIDsByMenuID(menuID)
	if err != nil {
		return err
	}
	if err := s.DB.Exec("DELETE FROM sys_role_menu WHERE menu_id = ?", menuID).Error; err != nil {
		return err
	}
	if err := s.DB.Where("menu_id = ?", menuID).Delete(&basemodel.SysMenu{}).Error; err != nil {
		return err
	}
	s.clearPermissionCacheForUsers(affectedUserIDs)
	return nil
}

// findAffectedUserIDsByMenuID 查找直接关联此菜单的用户（通过 role_menu -> user_role）
func (s *MenuService) findAffectedUserIDsByMenuID(menuID int) ([]int, error) {
	var userIDs []int
	if err := s.DB.Raw(`SELECT DISTINCT ur.user_id FROM sys_user_role ur
		JOIN sys_role_menu rm ON rm.role_id = ur.role_id
		WHERE rm.menu_id = ?`, menuID).Scan(&userIDs).Error; err != nil {
		return nil, err
	}
	return userIDs, nil
}

// findAffectedUserIDsByMenuSubtree 查找菜单子树关联的所有用户（mpath 匹配）
func (s *MenuService) findAffectedUserIDsByMenuSubtree(menuID int) ([]int, error) {
	var userIDs []int
	if err := s.DB.Raw(`SELECT DISTINCT ur.user_id FROM sys_user_role ur
		JOIN sys_role_menu rm ON rm.role_id = ur.role_id
		JOIN sys_menu m ON m.menu_id = rm.menu_id
		WHERE concat('.', m.mpath) LIKE concat('%.', ?, '.%')`, menuID).Scan(&userIDs).Error; err != nil {
		return nil, err
	}
	return userIDs, nil
}

// clearPermissionCacheForUsers 清除用户权限缓存
func (s *MenuService) clearPermissionCacheForUsers(userIDs []int) {
	if len(userIDs) == 0 {
		return
	}
	ctx := context.Background()
	pipe := rds.Client.Pipeline()
	for _, uid := range userIDs {
		pipe.Del(ctx, rediskey.AdminPermissions(uid))
		pipe.Del(ctx, rediskey.AdminRoleKeys(uid))
		pipe.Del(ctx, rediskey.AdminRoles(uid))
	}
	if _, err := pipe.Exec(ctx); err != nil {
		menuLog.Warnf("clear permission cache failed users=%d: %v", len(userIDs), err)
	}
}

// TreeNode 前端 tree 组件的节点
type TreeNode struct {
	ID       int         `json:"id"`
	Label    string      `json:"label"`
	ParentID *int        `json:"parentId"`
	Children []*TreeNode `json:"children,omitempty"`
}

// treeParentKey 将 *int parentId 转为 map key（nil 视为 0）
func treeParentKey(p *int) int {
	if p == nil {
		return 0
	}
	return *p
}

// treeParentPtr 将 int 转为 *int，0 转为 nil（根节点）
func treeParentPtr(v int) *int {
	if v == 0 {
		return nil
	}
	return &v
}

// MenuTreeselect 菜单树（用于下拉选择，对齐 NestJS 返回扁平列表含 parentId）
func (s *MenuService) MenuTreeselect() ([]*TreeNode, error) {
	var menus []struct {
		MenuID   int    `gorm:"column:menu_id"`
		MenuName string `gorm:"column:menu_name"`
		ParentID int    `gorm:"column:parent_menu_id"`
	}
	if err := s.DB.Table("sys_menu").
		Select("menu_id, menu_name, IFNULL(parent_menu_id, 0) AS parent_menu_id").
		Order("parent_menu_id, order_num").
		Find(&menus).Error; err != nil {
		return nil, err
	}

	nodes := make([]*TreeNode, 0, len(menus))
	for _, m := range menus {
		nodes = append(nodes, &TreeNode{
			ID:       m.MenuID,
			Label:    m.MenuName,
			ParentID: treeParentPtr(m.ParentID),
		})
	}
	return nodes, nil
}

// RoleMenuTreeselect 获取角色已选的菜单 IDs + 菜单树
func (s *MenuService) RoleMenuTreeselect(roleID int) (map[string]interface{}, error) {
	menus, err := s.MenuTreeselect()
	if err != nil {
		return nil, err
	}

	checkedKeys := []int{}
	if err := s.DB.Raw("SELECT menu_id FROM sys_role_menu WHERE role_id = ?", roleID).Scan(&checkedKeys).Error; err != nil {
		return nil, err
	}

	var role basemodel.SysRole
	if err := s.DB.Where("role_id = ?", roleID).First(&role).Error; err != nil {
		return nil, err
	}
	if role.MenuCheckStrictly {
		checkedKeys = filterLeafOnly(checkedKeys, menus)
	}
	if checkedKeys == nil {
		checkedKeys = []int{}
	}

	// 构建树结构（对齐 NestJS 返回 tree 而非 flat list）
	tree := buildTree(menus, 0)
	if tree == nil {
		tree = []*TreeNode{}
	}

	return map[string]interface{}{
		"checkedKeys": checkedKeys,
		"menus":       tree,
	}, nil
}

// buildTree 通用：把扁平节点构建成树
func buildTree(nodes []*TreeNode, rootParentID int) []*TreeNode {
	childMap := make(map[int][]*TreeNode)
	for _, n := range nodes {
		key := treeParentKey(n.ParentID)
		childMap[key] = append(childMap[key], n)
	}
	var build func(parentID int) []*TreeNode
	build = func(parentID int) []*TreeNode {
		children := childMap[parentID]
		for _, c := range children {
			c.Children = build(c.ID)
		}
		return children
	}
	return build(rootParentID)
}

// filterLeafOnly 只保留叶子节点（没有子节点的）
func filterLeafOnly(ids []int, tree []*TreeNode) []int {
	parentIDs := collectParentIDs(tree)
	var result []int
	for _, id := range ids {
		if !parentIDs[id] {
			result = append(result, id)
		}
	}
	return result
}

// collectParentIDs 收集所有有子节点的节点 ID（从扁平列表的 ParentID 推断）
func collectParentIDs(nodes []*TreeNode) map[int]bool {
	result := make(map[int]bool)
	for _, n := range nodes {
		if n.ParentID != nil && *n.ParentID != 0 {
			result[*n.ParentID] = true
		}
	}
	return result
}
