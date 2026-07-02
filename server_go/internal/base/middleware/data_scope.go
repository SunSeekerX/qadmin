package middleware

// DataScope 部门级数据隔离中间件
// 对标 NestJS DataScopeInterceptor (interceptors.ts:195-255)
// 根据用户角色的 dataScope 配置注入 WHERE 条件

import (
	"context"
	"encoding/json"
	"fmt"
	"strings"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/rediskey"
	"server_go/pkg/response"
)

const CtxDataScope = "dataScope"

// DataScopeRole 角色的数据隔离配置（对齐 AdminRoles 中的 RoleObj）
type DataScopeRole struct {
	RoleID    int    `json:"roleId"`
	RoleKey   string `json:"roleKey"`
	DataScope string `json:"dataScope"`
}

// DataScope 数据隔离中间件 — deptAlias 和 userAlias 是 SQL 表别名
// 调用方必须确保 SQL 查询中有对应的 JOIN 别名
func DataScope(deptAlias, userAlias string) gin.HandlerFunc {
	return func(c *gin.Context) {
		userID, _ := c.Get(CtxUserID)
		uid, _ := userID.(int)

		// 从 Redis 获取角色完整对象（RequiresPermissions 先执行，通常已经 reload 过缓存，这里 reload 是二道保险）
		ctx := context.Background()
		rolesJSON, err := getWithReload(ctx, rediskey.AdminRoles(uid), uid)
		if err != nil {
			response.Unauthorized(c, "登录状态已过期")
			c.Abort()
			return
		}

		var roles []DataScopeRole
		if err := json.Unmarshal([]byte(rolesJSON), &roles); err != nil {
			response.Fail(c, "读取数据权限失败")
			c.Abort()
			return
		}

		// admin 角色不做数据隔离
		for _, r := range roles {
			if r.RoleKey == "admin" {
				c.Set(CtxDataScope, "")
				c.Next()
				return
			}
		}

		deptIDStr, _ := c.Get(CtxDeptID)
		deptID, _ := deptIDStr.(string)
		hasDept := deptID != ""

		var conditions []string
		for _, role := range roles {
			switch role.DataScope {
			case "1": // 全部数据
				c.Set(CtxDataScope, "")
				c.Next()
				return
			case "2": // 自定义部门
				conditions = append(conditions, fmt.Sprintf(
					"%s.dept_id IN (SELECT dept_id FROM sys_role_dept WHERE role_id = %d)",
					deptAlias, role.RoleID))
			case "3": // 本部门（无部门降级为仅本人）
				if hasDept {
					conditions = append(conditions, fmt.Sprintf("%s.dept_id = %s", deptAlias, deptID))
				} else if userAlias != "" {
					conditions = append(conditions, fmt.Sprintf("%s.user_id = %d", userAlias, uid))
				}
			case "4": // 本部门及子部门（对齐 NestJS mpath 语义）
				if hasDept {
					conditions = append(conditions, fmt.Sprintf(
						"%s.dept_id IN (SELECT dept_id FROM sys_dept WHERE concat('.',mpath) LIKE '%%.%s.%%')",
						deptAlias, deptID))
				} else if userAlias != "" {
					conditions = append(conditions, fmt.Sprintf("%s.user_id = %d", userAlias, uid))
				}
			case "5": // 仅本人
				if userAlias != "" {
					conditions = append(conditions, fmt.Sprintf("%s.user_id = %d", userAlias, uid))
				}
			}
		}

		scope := ""
		if len(conditions) > 0 {
			scope = "(" + strings.Join(conditions, " OR ") + ")"
		} else if userAlias != "" {
			// fail-closed: 非 admin 且无任何数据权限规则时，只能看自己的数据
			scope = fmt.Sprintf("(%s.user_id = %d)", userAlias, uid)
		}

		c.Set(CtxDataScope, scope)
		c.Next()
	}
}
