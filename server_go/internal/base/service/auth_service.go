package service

import (
	"context"
	"crypto/rand"
	"encoding/json"
	"fmt"
	"strings"
	"time"

	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"

	"server_go/config"
	"server_go/internal/base/dto"
	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	"server_go/internal/base/tenant"
	"server_go/pkg/jwt"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/utils"
)

var authLog = logger.Named("AuthService")

type AuthService struct {
	DB *gorm.DB
}

func NewAuthService(db *gorm.DB) *AuthService {
	return &AuthService{DB: db}
}

func (s *AuthService) Login(username, password, ip, userAgent string, loginAttempts int, tenantID *int) (*dto.LoginResult, error) {
	var user basemodel.SysUser
	q := s.DB.Where("user_name = ? AND del_flag = '0'", username)
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID)
	}
	err := q.First(&user).Error
	if err != nil {
		return nil, fmt.Errorf("用户不存在")
	}

	if user.Status == "1" {
		return nil, fmt.Errorf("用户已停用")
	}

	if tenant.IsEnabled() {
		if err := tenant.NewTenantService(s.DB, nil).ValidTenant(user.TenantID); err != nil {
			return nil, err
		}
	}

	if err := utils.CheckBcrypt(password, user.Password); err != nil {
		return nil, fmt.Errorf("密码错误")
	}

	token, err := s.createAdminSession(context.Background(), &user, ip, userAgent)
	if err != nil {
		return nil, err
	}

	now := time.Now().UTC()
	if err := s.DB.Model(&basemodel.SysUser{}).Where("user_id = ?", user.UserID).Updates(map[string]interface{}{
		"login_ip":    ip,
		"login_date":  now,
		"update_time": now,
	}).Error; err != nil {
		return nil, fmt.Errorf("登录状态更新失败")
	}

	// 同步计算风险评分并落库（对齐 NestJS login.service.ts:95 → mon_log.service.ts:99）
	browser, os := parseUserAgent(userAgent)
	riskScore, riskDetail := s.calcRiskScore(user.UserName, ip, loginAttempts)
	log := basemodel.SysLoginLog{
		UserName:   user.UserName,
		IPAddr:     ip,
		Browser:    browser,
		OS:         os,
		Status:     "0",
		Msg:        "登录成功",
		LoginTime:  now.Format(utils.TimeFormatDateTime),
		RiskScore:  riskScore,
		RiskDetail: riskDetail,
	}
	if err := s.DB.Create(&log).Error; err != nil {
		return nil, err
	}

	return &dto.LoginResult{Token: token}, nil
}

// IssueTokenForUser 为已知用户编号签发登录 token（社交登录复用，对齐 NestJS issueTokenForSocial）。
// 不校验密码（调用方已通过第三方认证），其余 token/缓存/在线/登录日志流程与 Login 一致。
func (s *AuthService) IssueTokenForUser(userID int, ip, userAgent string) (*dto.LoginResult, error) {
	var user basemodel.SysUser
	if err := s.DB.Where("user_id = ? AND del_flag = '0'", userID).First(&user).Error; err != nil {
		return nil, fmt.Errorf("用户不存在")
	}
	if user.Status == "1" {
		return nil, fmt.Errorf("账号已被停用")
	}
	// 校验用户真实归属租户合法（存在/未停用/未过期），对齐 NestJS issueTokenForSocial 的 validTenant。
	// 拦截被绑定到失效租户的用户继续通过社交登录拿到后台 token。
	if tenant.IsEnabled() {
		if err := tenant.NewTenantService(s.DB, nil).ValidTenant(user.TenantID); err != nil {
			return nil, err
		}
	}
	ctx := context.Background()
	token, err := s.createAdminSession(ctx, &user, ip, userAgent)
	if err != nil {
		return nil, err
	}
	// 清除同 IP 登录失败计数（对齐 NestJS issueToken → resetLoginAttempts）
	rds.Client.Del(ctx, rediskey.AdminLoginAttempts(ip))
	now := time.Now().UTC()
	if err := s.DB.Model(&basemodel.SysUser{}).Where("user_id = ?", user.UserID).Updates(map[string]interface{}{
		"login_ip": ip, "login_date": now, "update_time": now,
	}).Error; err != nil {
		return nil, fmt.Errorf("登录状态更新失败")
	}
	browser, os := parseUserAgent(userAgent)
	s.DB.Create(&basemodel.SysLoginLog{
		UserName: user.UserName, IPAddr: ip, Browser: browser, OS: os,
		Status: "0", Msg: "社交登录成功", LoginTime: now.Format(utils.TimeFormatDateTime),
	})
	return &dto.LoginResult{Token: token}, nil
}

func (s *AuthService) Register(user *basemodel.SysUser) error {
	var count int64
	if err := s.DB.Model(&basemodel.SysUser{}).Where("user_name = ? AND del_flag = '0'", user.UserName).Count(&count).Error; err != nil {
		return err
	}
	if count > 0 {
		return fmt.Errorf("该用户名已存在，请更换")
	}
	if user.Email != "" {
		if err := s.DB.Model(&basemodel.SysUser{}).Where("email = ? AND del_flag = '0'", user.Email).Count(&count).Error; err != nil {
			return err
		}
		if count > 0 {
			return fmt.Errorf("该邮箱已存在，请更换")
		}
	}
	hash, err := utils.HashBcrypt(user.Password)
	if err != nil {
		return fmt.Errorf("密码加密失败")
	}
	user.Password = hash
	user.Salt = ""
	return s.DB.Create(user).Error
}

// calcRiskScore 登录风险评分（对齐 NestJS mon_log.service.ts:125-148）
func (s *AuthService) calcRiskScore(userName, ip string, loginAttempts int) (int, string) {
	detail := make(map[string]int)

	// 新 IP：该用户从未用此 IP 成功登录过
	var knownCount int64
	if err := s.DB.Model(&basemodel.SysLoginLog{}).Where("user_name = ? AND status = '0' AND ipaddr = ?", userName, ip).Limit(1).Count(&knownCount).Error; err == nil && knownCount == 0 {
		detail["newIp"] = 20
	}

	// 异常时间 (业务时区 0:00-6:00)
	bizHour := time.Now().In(utils.BizLoc).Hour()
	if bizHour >= 0 && bizHour < 6 {
		detail["oddHour"] = 10
	}

	// 连续失败次数（调用方在清零前已读取并传入）
	if loginAttempts >= 3 {
		detail["consecutiveFails"] = 25
	}

	score := 0
	for _, v := range detail {
		score += v
	}
	if score > 100 {
		score = 100
	}

	riskDetail := ""
	if len(detail) > 0 {
		b, err := json.Marshal(detail)
		if err != nil {
			return score, ""
		}
		riskDetail = string(b)
	}
	return score, riskDetail
}

func (s *AuthService) Logout(userID int, sessionID, token string) error {
	return revokeAdminSession(context.Background(), rds.Client, userID, sessionID, token)
}

// 多设备和存量会话共享这些权限值，重写时保留较长的剩余有效期。
func setAdminCache(ctx context.Context, pipe redis.Pipeliner, key, value string, idle int64) {
	const script = `
local ttl = math.max(redis.call('PTTL', KEYS[1]), tonumber(ARGV[2]) * 1000)
return redis.call('SET', KEYS[1], ARGV[1], 'PX', ttl)`
	pipe.Eval(ctx, script, []string{key}, value, idle)
}

type menuPermRow struct {
	MenuID   int     `gorm:"column:menu_id"`
	ParentID *int    `gorm:"column:parent_id"`
	Status   string  `gorm:"column:status"`
	Perms    *string `gorm:"column:perms"`
}

// filterEnabledMenuPermissions 过滤有效权限：排除自身停用或任一祖先停用的菜单（对齐 Rust auth_cache.rs / NestJS sys_menu.service.ts）
func filterEnabledMenuPermissions(menus []menuPermRow) []string {
	menuMap := make(map[int]*menuPermRow, len(menus))
	for i := range menus {
		menuMap[menus[i].MenuID] = &menus[i]
	}
	hasDisabledAncestor := func(m *menuPermRow) bool {
		curParent := m.ParentID
		visited := map[int]struct{}{m.MenuID: {}}
		for curParent != nil && *curParent != 0 {
			pid := *curParent
			if _, seen := visited[pid]; seen {
				break
			}
			visited[pid] = struct{}{}
			parent, ok := menuMap[pid]
			if !ok {
				break
			}
			if parent.Status != "0" {
				return true
			}
			curParent = parent.ParentID
		}
		return false
	}
	seenPerms := make(map[string]struct{})
	perms := make([]string, 0)
	for i := range menus {
		m := &menus[i]
		if m.Status != "0" || hasDisabledAncestor(m) {
			continue
		}
		if m.Perms == nil || *m.Perms == "" {
			continue
		}
		if _, exists := seenPerms[*m.Perms]; !exists {
			seenPerms[*m.Perms] = struct{}{}
			perms = append(perms, *m.Perms)
		}
	}
	return perms
}

func loadEnabledMenuPermissions(db *gorm.DB, userID int) ([]string, error) {
	var rows []menuPermRow
	if err := db.Raw(`
		SELECT m.menu_id, m.parent_menu_id AS parent_id, m.status,
		       CASE WHEN MAX(r.role_id) IS NULL THEN NULL ELSE m.perms END AS perms
		FROM sys_menu m
		LEFT JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
		LEFT JOIN sys_user_role ur ON ur.role_id = rm.role_id AND ur.user_id = ?
		LEFT JOIN sys_role r ON r.role_id = ur.role_id AND r.status = '0' AND r.del_flag = '0'
		GROUP BY m.menu_id, m.parent_menu_id, m.status, m.perms
	`, userID).Scan(&rows).Error; err != nil {
		return nil, err
	}
	return filterEnabledMenuPermissions(rows), nil
}

// isPlatformSuperAdmin 仅系统租户(tenant_id=0)用户持有系统租户(tenant_id=0)的 admin 角色才授予 *:*:* 超级权限
func isPlatformSuperAdmin(userTenantID int, roles []dto.RoleObj) bool {
	if userTenantID != tenant.SystemTenantID {
		return false
	}
	for _, r := range roles {
		if r.TenantID == tenant.SystemTenantID && r.RoleKey == "admin" {
			return true
		}
	}
	return false
}

// cacheUserInfo 缓存用户信息到 Redis，返回 deptName 供 AdminOnline 使用
func (s *AuthService) cacheUserInfo(ctx context.Context, user *basemodel.SysUser, ttl int64) (string, error) {
	uid := user.UserID

	pipe := rds.Client.Pipeline()
	setAdminCache(ctx, pipe, rediskey.AdminName(uid), user.UserName, ttl)
	setAdminCache(ctx, pipe, rediskey.AdminNickName(uid), user.NickName, ttl)

	// 加载角色标识
	var roleKeys []string
	var permissions []string
	if err := s.DB.Raw(`
		SELECT DISTINCT r.role_key FROM sys_role r
		INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
		WHERE ur.user_id = ? AND r.status = '0' AND r.del_flag = '0'
	`, uid).Scan(&roleKeys).Error; err != nil {
		return "", err
	}

	// 加载完整角色对象（供 DataScope 与超管租户锚点校验使用）
	var roleObjs []dto.RoleObj
	if err := s.DB.Raw(`
		SELECT r.role_id, r.role_key, r.data_scope, r.tenant_id FROM sys_role r
		INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
		WHERE ur.user_id = ? AND r.status = '0' AND r.del_flag = '0'
	`, uid).Scan(&roleObjs).Error; err != nil {
		return "", err
	}

	// 加载权限（排除自身停用及任一祖先停用的菜单，且仅系统租户0的admin角色授予 *:*:*）
	if isPlatformSuperAdmin(user.TenantID, roleObjs) {
		permissions = []string{"*:*:*"}
	} else {
		var err error
		permissions, err = loadEnabledMenuPermissions(s.DB, uid)
		if err != nil {
			return "", err
		}
	}

	roleKeyJSON, err := json.Marshal(roleKeys)
	if err != nil {
		return "", err
	}
	permJSON, err := json.Marshal(permissions)
	if err != nil {
		return "", err
	}
	roleObjJSON, err := json.Marshal(roleObjs)
	if err != nil {
		return "", err
	}
	setAdminCache(ctx, pipe, rediskey.AdminRoleKeys(uid), string(roleKeyJSON), ttl)
	setAdminCache(ctx, pipe, rediskey.AdminPermissions(uid), string(permJSON), ttl)
	setAdminCache(ctx, pipe, rediskey.AdminRoles(uid), string(roleObjJSON), ttl)

	// 部门信息（无部门时显式清理旧缓存键，对齐 GetInfo 与 NestJS/Rust 跨栈契约）
	deptName := ""
	if user.DeptID != nil && *user.DeptID > 0 {
		if err := s.DB.Raw("SELECT dept_name FROM sys_dept WHERE dept_id = ?", *user.DeptID).Scan(&deptName).Error; err != nil {
			return "", err
		}
		setAdminCache(ctx, pipe, rediskey.AdminDeptID(uid), fmt.Sprintf("%d", *user.DeptID), ttl)
		setAdminCache(ctx, pipe, rediskey.AdminDeptName(uid), deptName, ttl)
	} else {
		pipe.Del(ctx, rediskey.AdminDeptID(uid), rediskey.AdminDeptName(uid))
	}

	if _, err := pipe.Exec(ctx); err != nil {
		return "", err
	}
	authLog.Debugf("cached user info for uid=%d, roles=%v", uid, roleKeys)
	return deptName, nil
}

// 密码和社交登录共享同一会话策略，新多设备登录不修改旧会话的 Set。
func (s *AuthService) createAdminSession(ctx context.Context, user *basemodel.SysUser, ip, userAgent string) (string, error) {
	uid := user.UserID
	version, err := ensureAdminVersion(ctx, uid)
	if err != nil {
		return "", fmt.Errorf("读取登录版本失败")
	}
	ttl, _ := config.C.App.AdminSessionLimits()
	deptName, err := s.cacheUserInfo(ctx, user, ttl)
	if err != nil {
		return "", err
	}
	sessionID := generateAdminSessionID()
	tokenKey := rediskey.AdminToken(uid)
	if user.AllowMultiSession == 1 || config.C.App.IsDemoEnv {
		tokenKey = rediskey.AdminSessionToken(uid, sessionID)
	} else if err := clearAdminSessions(ctx, rds.Client, uid); err != nil {
		return "", err
	}
	token, err := jwt.GenerateToken(uid, version, sessionID, user.TenantID)
	if err != nil {
		return "", fmt.Errorf("生成token失败")
	}
	browser, os := parseUserAgent(userAgent)
	onlineKey := rediskey.AdminOnlineSession(user.UserID, sessionID)
	info := dto.OnlineInfo{
		TokenID:       onlineKey,
		UserName:      user.UserName,
		Browser:       browser,
		OS:            os,
		IPAddr:        ip,
		LoginLocation: "",
		LoginTime:     time.Now().UTC().Format(utils.TimeFormatDateTime),
		DeptName:      deptName,
		SessionID:     sessionID,
		JWTToken:      token,
	}
	data, err := json.Marshal(info)
	if err != nil {
		return "", err
	}
	const script = `
if redis.call('GET', KEYS[3]) ~= ARGV[3] then return 0 end
redis.call('SET', KEYS[1], ARGV[1], 'EX', ARGV[4])
redis.call('SET', KEYS[2], ARGV[2], 'EX', ARGV[4])
return 1`
	created, err := rds.Client.Eval(ctx, script, []string{tokenKey, onlineKey, rediskey.AdminVersion(uid)}, token, data, version, ttl).Int()
	if err != nil {
		return "", err
	}
	if created == 0 {
		return "", fmt.Errorf("用户信息已被修改")
	}
	return token, nil
}

// WriteLoginLog 写登录日志（供 handler 在登录失败时调用）
func (s *AuthService) WriteLoginLog(userName, ip, userAgent, status, msg string) {
	browser, os := parseUserAgent(userAgent)
	go func() {
		if err := s.DB.Create(&basemodel.SysLoginLog{
			UserName:  userName,
			IPAddr:    ip,
			Browser:   browser,
			OS:        os,
			Status:    status,
			Msg:       msg,
			LoginTime: time.Now().UTC().Format(utils.TimeFormatDateTime),
		}).Error; err != nil {
			authLog.Warnf("WriteLoginLog failed user=%s ip=%s: %v", userName, ip, err)
		}
	}()
}

// GetInfo 获取当前用户信息（每次从 DB 重新加载角色/权限并回填 Redis）
func (s *AuthService) GetInfo(userID int) (map[string]interface{}, error) {
	var user basemodel.SysUser
	if err := s.DB.Where("user_id = ?", userID).First(&user).Error; err != nil {
		return nil, err
	}

	ctx := context.Background()
	ttl, _ := config.C.App.AdminSessionLimits()

	// 从 DB 加载角色
	var roleKeys []string
	if err := s.DB.Raw(`
		SELECT DISTINCT r.role_key FROM sys_role r
		INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
		WHERE ur.user_id = ? AND r.status = '0' AND r.del_flag = '0'
	`, userID).Scan(&roleKeys).Error; err != nil {
		return nil, err
	}

	// 加载完整角色对象（供 DataScope 与超管租户锚点校验使用）
	var roleObjs []dto.RoleObj
	if err := s.DB.Raw(`
		SELECT r.role_id, r.role_key, r.data_scope, r.tenant_id FROM sys_role r
		INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
		WHERE ur.user_id = ? AND r.status = '0' AND r.del_flag = '0'
	`, userID).Scan(&roleObjs).Error; err != nil {
		return nil, err
	}

	// 从 DB 加载权限（仅系统租户0用户持有系统租户0的 admin 角色才授予 *:*:*）
	var permissions []string
	if len(roleKeys) == 0 {
		permissions = []string{}
	} else if isPlatformSuperAdmin(user.TenantID, roleObjs) {
		permissions = []string{"*:*:*"}
	} else {
		var err error
		permissions, err = loadEnabledMenuPermissions(s.DB, userID)
		if err != nil {
			return nil, err
		}
	}

	// 部门信息
	var dept *basemodel.SysDept
	if user.DeptID != nil {
		var d basemodel.SysDept
		if err := s.DB.Where("dept_id = ? AND del_flag = '0'", *user.DeptID).First(&d).Error; err == nil {
			dept = &d
		}
	}
	user.Dept = nil // 清空，下面通过 userData map 注入

	// 用户岗位对象
	var posts []basemodel.SysPost
	if err := s.DB.Raw(`
		SELECT p.* FROM sys_post p
		INNER JOIN sys_user_post up ON up.post_id = p.post_id
		WHERE up.user_id = ?
	`, userID).Scan(&posts).Error; err != nil {
		return nil, err
	}
	if posts == nil {
		posts = []basemodel.SysPost{}
	}

	// 用户角色对象（完整 role 对象，对齐 NestJS getInfo 返回的 user.roles）
	var userRoleObjs []basemodel.SysRole
	if err := s.DB.Raw(`
		SELECT r.* FROM sys_role r
		INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
		WHERE ur.user_id = ? AND r.status = '0' AND r.del_flag = '0'
	`, userID).Scan(&userRoleObjs).Error; err != nil {
		return nil, err
	}
	if userRoleObjs == nil {
		userRoleObjs = []basemodel.SysRole{}
	}

	// 构建 user map，注入 dept/posts/roles（精简字段对齐 NestJS）
	userJSON, err := json.Marshal(user)
	if err != nil {
		return nil, err
	}
	var userData map[string]interface{}
	if err := json.Unmarshal(userJSON, &userData); err != nil {
		return nil, err
	}
	if dept != nil {
		// 对齐 NestJS: dept 用 parentDeptId 字段（不用 parentId）
		var parentDeptID interface{} = dept.ParentDeptID
		userData["dept"] = map[string]interface{}{
			"deptId":       dept.DeptID,
			"parentDeptId": parentDeptID,
			"deptName":     dept.DeptName,
			"orderNum":     dept.OrderNum,
			"leader":       dept.Leader,
			"phone":        dept.Phone,
			"email":        dept.Email,
			"status":       dept.Status,
			"createTime":   dept.CreateTime,
			"updateTime":   dept.UpdateTime,
			"createBy":     dept.CreateBy,
			"updateBy":     dept.UpdateBy,
			"remark":       dept.Remark,
			"delFlag":      dept.DelFlag,
			"mpath":        dept.Mpath,
		}
	} else {
		userData["dept"] = nil
	}
	postVOs := make([]map[string]interface{}, 0, len(posts))
	for _, p := range posts {
		postVOs = append(postVOs, map[string]interface{}{
			"postId":     p.PostID,
			"postCode":   p.PostCode,
			"postName":   p.PostName,
			"postSort":   p.PostSort,
			"status":     p.Status,
			"createTime": p.CreateTime,
			"updateTime": p.UpdateTime,
			"createBy":   p.CreateBy,
			"updateBy":   p.UpdateBy,
			"remark":     p.Remark,
		})
	}
	roleVOs := make([]map[string]interface{}, 0, len(userRoleObjs))
	for _, r := range userRoleObjs {
		roleVOs = append(roleVOs, map[string]interface{}{
			"roleId":            r.RoleID,
			"roleName":          r.RoleName,
			"roleKey":           r.RoleKey,
			"roleSort":          r.RoleSort,
			"dataScope":         r.DataScope,
			"menuCheckStrictly": r.MenuCheckStrictly,
			"deptCheckStrictly": r.DeptCheckStrictly,
			"delFlag":           r.DelFlag,
			"status":            r.Status,
			"createTime":        r.CreateTime,
			"updateTime":        r.UpdateTime,
			"createBy":          r.CreateBy,
			"updateBy":          r.UpdateBy,
			"remark":            r.Remark,
		})
	}
	userData["posts"] = postVOs
	userData["roles"] = roleVOs

	// 回填 Redis（对齐 cacheUserInfo 的全量字段）
	roleKeyJSON, err := json.Marshal(roleKeys)
	if err != nil {
		return nil, err
	}
	permJSON, err := json.Marshal(permissions)
	if err != nil {
		return nil, err
	}
	roleObjJSON, err := json.Marshal(roleObjs)
	if err != nil {
		return nil, err
	}
	pipe := rds.Client.Pipeline()
	setAdminCache(ctx, pipe, rediskey.AdminRoleKeys(userID), string(roleKeyJSON), ttl)
	setAdminCache(ctx, pipe, rediskey.AdminPermissions(userID), string(permJSON), ttl)
	setAdminCache(ctx, pipe, rediskey.AdminRoles(userID), string(roleObjJSON), ttl)
	setAdminCache(ctx, pipe, rediskey.AdminName(userID), user.UserName, ttl)
	setAdminCache(ctx, pipe, rediskey.AdminNickName(userID), user.NickName, ttl)
	if user.DeptID != nil && *user.DeptID > 0 {
		deptName := ""
		if dept != nil {
			deptName = dept.DeptName
		}
		setAdminCache(ctx, pipe, rediskey.AdminDeptID(userID), fmt.Sprintf("%d", *user.DeptID), ttl)
		setAdminCache(ctx, pipe, rediskey.AdminDeptName(userID), deptName, ttl)
	} else {
		pipe.Del(ctx, rediskey.AdminDeptID(userID))
		pipe.Del(ctx, rediskey.AdminDeptName(userID))
	}
	if _, err := pipe.Exec(ctx); err != nil {
		return nil, err
	}

	return map[string]interface{}{
		"user":        userData,
		"roles":       roleKeys,
		"permissions": permissions,
	}, nil
}

// ReloadPermissionCache 从 DB 重建指定用户的权限缓存到 Redis（对齐 NestJS guard 的 reloadPermissions）
func (s *AuthService) ReloadPermissionCache(userID int) error {
	var user basemodel.SysUser
	if err := s.DB.Where("user_id = ? AND del_flag = '0'", userID).First(&user).Error; err != nil {
		return err
	}
	if user.Status == "1" {
		return fmt.Errorf("user %d is disabled", userID)
	}
	ctx := context.Background()
	ttl, _ := config.C.App.AdminSessionLimits()
	_, err := s.cacheUserInfo(ctx, &user, ttl)
	return err
}

// parseUserAgent 简单解析 User-Agent 得到浏览器和操作系统
func parseUserAgent(ua string) (browser, os string) {
	ua = strings.ToLower(ua)
	switch {
	case strings.Contains(ua, "edg"):
		browser = "Edge"
	case strings.Contains(ua, "chrome") && !strings.Contains(ua, "edg"):
		browser = "Chrome"
	case strings.Contains(ua, "firefox"):
		browser = "Firefox"
	case strings.Contains(ua, "safari") && !strings.Contains(ua, "chrome"):
		browser = "Safari"
	default:
		browser = "Unknown"
	}
	switch {
	case strings.Contains(ua, "windows"):
		os = "Windows"
	case strings.Contains(ua, "mac os"):
		os = "macOS"
	case strings.Contains(ua, "linux"):
		os = "Linux"
	case strings.Contains(ua, "android"):
		os = "Android"
	case strings.Contains(ua, "iphone") || strings.Contains(ua, "ipad"):
		os = "iOS"
	default:
		os = "Unknown"
	}
	return
}

func generateAdminSessionID() string {
	var bytes [6]byte
	if _, err := rand.Read(bytes[:]); err != nil {
		return fmt.Sprintf("%d", time.Now().UnixNano())
	}
	return fmt.Sprintf("%x", bytes[:])
}
