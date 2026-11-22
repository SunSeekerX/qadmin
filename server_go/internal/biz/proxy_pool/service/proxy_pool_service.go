package proxyservice

import (
	"errors"
	"fmt"
	"regexp"
	"strconv"
	"strings"
	"time"

	"gorm.io/gorm"
	"gorm.io/gorm/clause"

	"server_go/config"
	proxycore "server_go/internal/biz/proxy_pool/core"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	"server_go/pkg/logger"
	"server_go/pkg/types"
)

var poolLog = logger.Named("ProxyPool")

// ProxyPoolService 代理池管理服务
type ProxyPoolService struct {
	DB         *gorm.DB
	runtimeSvc *ProxyRuntimeService // 可选注入，避免循环依赖
	tenantID   *int
}

func NewProxyPoolService(db *gorm.DB) *ProxyPoolService {
	return &ProxyPoolService{DB: db}
}

// ForTenant 只派生无状态查询服务，运行态始终复用原实例，避免复制锁和缓存。
func (s *ProxyPoolService) ForTenant(tenantID *int) *ProxyPoolService {
	return &ProxyPoolService{DB: s.DB, runtimeSvc: s.runtimeSvc, tenantID: tenantID}
}

func (s *ProxyPoolService) scope(db *gorm.DB) *gorm.DB {
	if s.tenantID == nil {
		return db
	}
	return db.Where(clause.Eq{Column: clause.Column{Table: clause.CurrentTable, Name: "tenant_id"}, Value: *s.tenantID})
}

func (s *ProxyPoolService) Query() *gorm.DB { return s.scope(s.DB) }

// 单配置始终按有效租户唯一定位；关闭多租户时只使用系统配置。
func (s *ProxyPoolService) ConfigQuery() *gorm.DB {
	return s.DB.Where("tenant_id = ?", s.TenantID())
}

func (s *ProxyPoolService) TenantID() int {
	if config.C.App.TenantEnable && s.tenantID != nil {
		return *s.tenantID
	}
	return 0
}

func (s *ProxyPoolService) ProfileQuery() *gorm.DB {
	if s.tenantID == nil {
		return s.DB
	}
	return s.DB.Where("(tenant_id = ? OR (tenant_id = 0 AND is_builtin = 1))", *s.tenantID)
}

func (s *ProxyPoolService) ValidateTransportConfig(value interface{}) error {
	parsed := parseTransportConfigFromJSONMap(value)
	if value != nil && parsed == nil { return fmt.Errorf("传输配置无效") }
	if parsed != nil && parsed.TlsFingerprintProfileId != nil && *parsed.TlsFingerprintProfileId > 0 {
		var profile proxymodel.TlsFingerprintProfile
		return s.ProfileQuery().First(&profile, *parsed.TlsFingerprintProfileId).Error
	}
	return nil
}

// SetRuntimeService 注入运行态服务（Init 后调用）
func (s *ProxyPoolService) SetRuntimeService(rs *ProxyRuntimeService) {
	s.runtimeSvc = rs
}

// ========== 查询请求 ==========

type QueryProxyReq struct {
	Name      string `form:"name"`
	Status    *int   `form:"status"`
	IsHealthy *int   `form:"isHealthy"`
	GroupID   *int   `form:"groupId"`
	PageNum   int    `form:"pageNum"`
	PageSize  int    `form:"pageSize"`
}

func SanitizeTransportConfig(tc types.JSONMap) types.JSONMap {
	if tc == nil {
		return nil
	}
	cleaned := make(types.JSONMap)
	for key, value := range tc {
		if value == nil {
			continue
		}
		cleaned[key] = value
	}
	if len(cleaned) == 0 {
		return nil
	}
	return cleaned
}

// ========== 初始化 ==========

// GetInitData 页面初始化数据（代理+分组+关联+健康检查配置）
func (s *ProxyPoolService) GetInitData(healthSvc *ProxyHealthService) (map[string]interface{}, error) {
	var proxies []proxymodel.ProxyPool
	var groups []proxymodel.ProxyGroup
	var rels []proxymodel.ProxyGroupRel

	if err := s.Query().Order("id DESC").Find(&proxies).Error; err != nil {
		return nil, err
	}
	if err := s.Query().Order("sort ASC, id ASC").Find(&groups).Error; err != nil {
		return nil, err
	}
	if err := s.Query().Find(&rels).Error; err != nil {
		return nil, err
	}

	// 构建代理→分组映射
	proxyGroups := make(map[int][]int)
	for _, rel := range rels {
		proxyGroups[rel.ProxyID] = append(proxyGroups[rel.ProxyID], rel.GroupID)
	}

	// 全局传输配置（对齐 NestJS: 从 biz_proxy_config config_key='transport' 读取）
	var transportConfig interface{}
	var proxyConfig proxymodel.ProxyConfig
	if err := s.ConfigQuery().Where("config_key = ?", "transport").First(&proxyConfig).Error; err == nil && proxyConfig.ConfigJSON != nil {
		transportConfig = proxyConfig.ConfigJSON
	} else if err != nil && !errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, err
	} else {
		transportConfig = map[string]interface{}{}
	}

	healthConfig, err := s.GetHealthCheckConfig()
	if err != nil {
		return nil, err
	}
	return map[string]interface{}{
		"proxies":           map[string]interface{}{"rows": proxies, "total": len(proxies)},
		"groups":            map[string]interface{}{"rows": groups},
		"proxyGroups":       proxyGroups,
		"healthCheckConfig": healthConfig,
		"transportConfig":   transportConfig,
	}, nil
}

// ========== 代理 CRUD ==========

// List 列表查询（支持分页和筛选）
func (s *ProxyPoolService) List(req QueryProxyReq) ([]proxymodel.ProxyPool, int64, error) {
	q := s.Query().Model(&proxymodel.ProxyPool{})
	if req.GroupID != nil {
		members := s.Query().Model(&proxymodel.ProxyGroupRel{}).Select("proxy_id").Where("group_id = ?", *req.GroupID)
		q = q.Where("id IN (?)", members)
	}

	if req.Name != "" {
		q = q.Where("name LIKE ?", "%"+req.Name+"%")
	}
	if req.Status != nil {
		q = q.Where("status = ?", *req.Status)
	}
	if req.IsHealthy != nil {
		q = q.Where("is_healthy = ?", *req.IsHealthy)
	}

	var total int64
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}

	var list []proxymodel.ProxyPool
	q = q.Order("id DESC")

	// 有分页参数才分页
	if req.PageNum > 0 && req.PageSize > 0 {
		q = q.Offset((req.PageNum - 1) * req.PageSize).Limit(req.PageSize)
	}

	if err := q.Find(&list).Error; err != nil {
		return nil, 0, err
	}
	return list, total, nil
}

// GetByID 获取单个代理
func (s *ProxyPoolService) GetByID(id int) (*proxymodel.ProxyPool, error) {
	var p proxymodel.ProxyPool
	if err := s.Query().First(&p, id).Error; err != nil {
		return nil, err
	}
	return &p, nil
}

// Create 创建代理
func (s *ProxyPoolService) Create(p *proxymodel.ProxyPool) error {
	p.TenantID = s.TenantID()
	if p.BackupProxyID != nil && *p.BackupProxyID > 0 {
		if _, err := s.GetByID(*p.BackupProxyID); err != nil { return err }
	}
	if err := s.ValidateTransportConfig(p.TransportConfig); err != nil { return err }
	now := time.Now().UTC()
	p.CreateTime = types.FlexTime{now}
	p.UpdateTime = types.FlexTime{now}
	if err := s.DB.Create(p).Error; err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		return s.runtimeSvc.OnProxyChanged(p.ID)
	}
	return nil
}

// BatchCreate 批量创建代理
func (s *ProxyPoolService) BatchCreate(items []proxymodel.ProxyPool) (created int, failed int, createdIDs []int, errors []map[string]interface{}) {
	// URL 校验正则: protocol://[user:pass@]host:port
	// socks4 已移除：Go 标准库不支持 socks4 dial，双端共享 DB 不再接受 socks4 配置 [人工决策-2026-06-08 03:13:58]
	urlPattern := regexp.MustCompile(`(?i)^(https?|socks5|socks5h|socks5\+tls)://([^:@]+:[^:@]+@)?[^:/?#]+:\d+$`)

	var validItems []proxymodel.ProxyPool
	for i, item := range items {
		url := strings.TrimSpace(item.URL)
		if url == "" {
			errors = append(errors, map[string]interface{}{"index": i, "url": item.URL, "reason": "URL 为空"})
			continue
		}
		if !urlPattern.MatchString(url) {
			errors = append(errors, map[string]interface{}{"index": i, "url": url, "reason": "URL 格式错误，需要 protocol://host:port"})
			continue
		}
		item.URL = url
		validItems = append(validItems, item)
	}

	if len(validItems) == 0 {
		return 0, len(errors), nil, errors
	}

	now := time.Now().UTC()
	for i := range validItems {
		validItems[i].TenantID = s.TenantID()
		validItems[i].CreateTime = types.FlexTime{now}
		validItems[i].UpdateTime = types.FlexTime{now}
	}

	if err := s.DB.Create(&validItems).Error; err != nil {
		poolLog.Warnf("批量创建代理失败: %v", err)
		return 0, len(items), nil, errors
	}

	for _, p := range validItems {
		createdIDs = append(createdIDs, p.ID)
	}
	// 批量创建的代理也需要进入运行态
	if s.runtimeSvc != nil {
		for _, p := range validItems {
			if err := s.runtimeSvc.OnProxyChanged(p.ID); err != nil {
				return 0, len(items), nil, append(errors, map[string]interface{}{"id": p.ID, "reason": err.Error()})
			}
		}
	}
	return len(validItems), len(errors), createdIDs, errors
}

// Update 更新代理
func (s *ProxyPoolService) Update(id int, updates map[string]interface{}) error {
	if _, err := s.GetByID(id); err != nil { return err }
	if value, ok := updates["backup_proxy_id"]; ok && value != nil {
		backupID, err := strconv.Atoi(fmt.Sprint(value))
		if err != nil || backupID < 0 { return fmt.Errorf("备用代理编号无效") }
		if backupID > 0 { if _, err := s.GetByID(backupID); err != nil { return err } }
	}
	if value, ok := updates["transport_config"]; ok { if err := s.ValidateTransportConfig(value); err != nil { return err } }
	delete(updates, "tenant_id")
	delete(updates, "tenantId")
	delete(updates, "id")
	updates["update_time"] = time.Now().UTC()
	if err := s.Query().Model(&proxymodel.ProxyPool{}).Where("id = ?", id).Updates(updates).Error; err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		return s.runtimeSvc.OnProxyChanged(id)
	}
	return nil
}

// Delete 删除代理（同时删除关联，事务保护）
func (s *ProxyPoolService) Delete(id int) error {
	if _, err := s.GetByID(id); err != nil { return err }
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := s.scope(tx).Where("proxy_id = ?", id).Delete(&proxymodel.ProxyGroupRel{}).Error; err != nil {
			return err
		}
		return s.scope(tx).Delete(&proxymodel.ProxyPool{}, id).Error
	})
	if err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		return s.runtimeSvc.OnProxyDeleted(id)
	}
	return nil
}

// BatchDelete 批量删除代理（同时删除关联，事务保护）
func (s *ProxyPoolService) BatchDelete(ids []int) error {
	unique := make(map[int]bool)
	for _, id := range ids { unique[id] = true }
	var owned int64
	if err := s.Query().Model(&proxymodel.ProxyPool{}).Where("id IN ?", ids).Count(&owned).Error; err != nil { return err }
	if owned != int64(len(unique)) { return gorm.ErrRecordNotFound }
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := s.scope(tx).Where("proxy_id IN ?", ids).Delete(&proxymodel.ProxyGroupRel{}).Error; err != nil {
			return err
		}
		return s.scope(tx).Delete(&proxymodel.ProxyPool{}, ids).Error
	})
	if err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		for _, id := range ids {
			if err := s.runtimeSvc.OnProxyDeleted(id); err != nil {
				return err
			}
		}
	}
	return nil
}

// ========== 分组管理 ==========

// ListGroups 获取所有分组
func (s *ProxyPoolService) ListGroups() ([]proxymodel.ProxyGroup, error) {
	var list []proxymodel.ProxyGroup
	if err := s.Query().Order("sort ASC, id ASC").Find(&list).Error; err != nil {
		return nil, err
	}
	return list, nil
}

// CreateGroup 创建分组
func (s *ProxyPoolService) CreateGroup(g *proxymodel.ProxyGroup) error {
	g.TenantID = s.TenantID()
	if err := s.ValidateTransportConfig(g.TransportConfig); err != nil { return err }
	now := time.Now().UTC()
	g.CreateTime = types.FlexTime{now}
	g.UpdateTime = types.FlexTime{now}
	if err := s.DB.Create(g).Error; err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		return s.runtimeSvc.OnGroupChanged()
	}
	return nil
}

// UpdateGroup 更新分组
func (s *ProxyPoolService) UpdateGroup(id int, updates map[string]interface{}) error {
	var existing proxymodel.ProxyGroup
	if err := s.Query().First(&existing, id).Error; err != nil { return err }
	if value, ok := updates["transport_config"]; ok { if err := s.ValidateTransportConfig(value); err != nil { return err } }
	delete(updates, "tenant_id")
	delete(updates, "tenantId")
	delete(updates, "id")
	updates["update_time"] = time.Now().UTC()
	if err := s.Query().Model(&proxymodel.ProxyGroup{}).Where("id = ?", id).Updates(updates).Error; err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		return s.runtimeSvc.OnGroupChanged()
	}
	return nil
}

// DeleteGroup 删除分组（同时删除关联）
func (s *ProxyPoolService) DeleteGroup(id int) error {
	var existing proxymodel.ProxyGroup
	if err := s.Query().First(&existing, id).Error; err != nil { return err }
	var rels []proxymodel.ProxyGroupRel
	if err := s.Query().Where("group_id = ?", id).Find(&rels).Error; err != nil {
		return err
	}
	if err := s.Query().Where("group_id = ?", id).Delete(&proxymodel.ProxyGroupRel{}).Error; err != nil {
		return err
	}
	if err := s.Query().Delete(&proxymodel.ProxyGroup{}, id).Error; err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		for _, rel := range rels {
			if configVal, ok := s.runtimeSvc.proxyConfigs.Load(rel.ProxyID); ok {
				config := configVal.(*proxycore.ProxyStaticConfig)
				nextGroupIDs := make([]int, 0, len(config.GroupIDs))
				for _, groupID := range config.GroupIDs {
					if groupID != id {
						nextGroupIDs = append(nextGroupIDs, groupID)
					}
				}
				config.GroupIDs = nextGroupIDs
			}
		}
		return s.runtimeSvc.OnGroupChanged()
	}
	return nil
}

// ========== 代理-分组关联 ==========

// GetProxyGroupIDs 获取代理的分组 ID 列表
func (s *ProxyPoolService) GetProxyGroupIDs(proxyID int) ([]int, error) {
	var rels []proxymodel.ProxyGroupRel
	if err := s.Query().Where("proxy_id = ?", proxyID).Find(&rels).Error; err != nil {
		return nil, err
	}
	ids := make([]int, len(rels))
	for i, r := range rels {
		ids[i] = r.GroupID
	}
	return ids, nil
}

// SetProxyGroups 设置代理的分组（先删再加）
func (s *ProxyPoolService) SetProxyGroups(proxyID int, groupIDs []int) error {
	if _, err := s.GetByID(proxyID); err != nil { return err }
	unique := make(map[int]bool)
	for _, id := range groupIDs { unique[id] = true }
	var owned int64
	if len(unique) > 0 {
		if err := s.Query().Model(&proxymodel.ProxyGroup{}).Where("id IN ?", groupIDs).Count(&owned).Error; err != nil { return err }
		if owned != int64(len(unique)) { return gorm.ErrRecordNotFound }
	}
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := s.scope(tx).Where("proxy_id = ?", proxyID).Delete(&proxymodel.ProxyGroupRel{}).Error; err != nil {
			return err
		}
		seen := make(map[int]bool)
		var rels []proxymodel.ProxyGroupRel
		now := time.Now().UTC()
		for _, gid := range groupIDs {
			if seen[gid] {
				continue
			}
			seen[gid] = true
			rels = append(rels, proxymodel.ProxyGroupRel{
				TenantID: s.TenantID(),
				ProxyID: proxyID,
				GroupID: gid,
				BaseEntity: types.BaseEntity{
					CreateTime: types.FlexTime{now},
					UpdateTime: types.FlexTime{now},
				},
			})
		}
		if len(rels) > 0 {
			if err := tx.Create(&rels).Error; err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		return s.runtimeSvc.OnProxyChanged(proxyID)
	}
	return nil
}

// BatchGetProxyGroups 批量获取代理的分组 ID
func (s *ProxyPoolService) BatchGetProxyGroups(proxyIDs []int) (map[int][]int, error) {
	if len(proxyIDs) == 0 {
		return map[int][]int{}, nil
	}
	var rels []proxymodel.ProxyGroupRel
	if err := s.Query().Where("proxy_id IN ?", proxyIDs).Find(&rels).Error; err != nil {
		return nil, err
	}
	result := make(map[int][]int)
	for _, r := range rels {
		result[r.ProxyID] = append(result[r.ProxyID], r.GroupID)
	}
	return result, nil
}

// ========== 健康检查配置 ==========

const healthConfigKey = "health_check"

// HealthCheckConfig 健康检查配置
type HealthCheckConfig struct {
	CronEnabled bool `json:"cronEnabled"`
}

// HealthCheckConfigUpdate 健康检查配置更新请求（指针字段实现 partial merge）
type HealthCheckConfigUpdate struct {
	CronEnabled *bool `json:"cronEnabled"`
}

// GetHealthCheckConfig 获取健康检查配置
func (s *ProxyPoolService) GetHealthCheckConfig() (*HealthCheckConfig, error) {
	var cfg proxymodel.ProxyConfig
	err := s.ConfigQuery().Where("config_key = ?", healthConfigKey).First(&cfg).Error
	if err != nil {
		if !errors.Is(err, gorm.ErrRecordNotFound) { return nil, err }
		// 不存在则返回默认
		return &HealthCheckConfig{CronEnabled: true}, nil
	}
	result := &HealthCheckConfig{CronEnabled: true}
	if v, ok := cfg.ConfigJSON["cronEnabled"]; ok {
		if b, ok := v.(bool); ok {
			result.CronEnabled = b
		}
	}
	return result, nil
}

// UpdateHealthCheckConfig 更新健康检查配置（partial merge，省略字段保留旧值）
func (s *ProxyPoolService) UpdateHealthCheckConfig(data HealthCheckConfigUpdate) (*HealthCheckConfig, error) {
	// 先读取当前配置
	current, err := s.GetHealthCheckConfig()
	if err != nil {
		return nil, err
	}
	// partial merge
	if data.CronEnabled != nil {
		current.CronEnabled = *data.CronEnabled
	}
	jsonVal := types.JSONMap{"cronEnabled": current.CronEnabled}

	var cfg proxymodel.ProxyConfig
	findErr := s.ConfigQuery().Where("config_key = ?", healthConfigKey).First(&cfg).Error
	if findErr != nil {
		if !errors.Is(findErr, gorm.ErrRecordNotFound) { return nil, findErr }
		// 不存在则创建
		now := time.Now().UTC()
		cfg = proxymodel.ProxyConfig{
			TenantID: s.TenantID(),
			ConfigKey:   healthConfigKey,
			Description: strPtr("健康检查配置"),
			ConfigJSON:  jsonVal,
			ConfigValue: strPtr(""),
		}
		cfg.CreateTime = types.FlexTime{now}
		cfg.UpdateTime = types.FlexTime{now}
		if err := s.DB.Create(&cfg).Error; err != nil {
			return nil, err
		}
	} else {
		if err := s.ConfigQuery().Model(&proxymodel.ProxyConfig{}).Where("id = ?", cfg.ID).Updates(map[string]interface{}{
			"config_json": jsonVal,
			"update_time": time.Now().UTC(),
		}).Error; err != nil {
			return nil, err
		}
	}
	poolLog.Infof("健康检查配置已更新: cronEnabled=%v", current.CronEnabled)
	return current, nil
}

func strPtr(s string) *string { return &s }

// FormatMessage 格式化消息
func FormatMessage(tpl string, args ...interface{}) string {
	return fmt.Sprintf(tpl, args...)
}
