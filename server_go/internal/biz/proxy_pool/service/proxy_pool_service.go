package proxyservice

import (
	"errors"
	"fmt"
	"regexp"
	"strings"
	"time"

	"gorm.io/gorm"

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
}

func NewProxyPoolService(db *gorm.DB) *ProxyPoolService {
	return &ProxyPoolService{DB: db}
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

	if err := s.DB.Order("id DESC").Find(&proxies).Error; err != nil {
		return nil, err
	}
	if err := s.DB.Order("sort ASC, id ASC").Find(&groups).Error; err != nil {
		return nil, err
	}
	if err := s.DB.Find(&rels).Error; err != nil {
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
	if err := s.DB.Where("config_key = ?", "transport").First(&proxyConfig).Error; err == nil && proxyConfig.ConfigJSON != nil {
		transportConfig = proxyConfig.ConfigJSON
	} else if err != nil && !errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, err
	} else {
		transportConfig = map[string]interface{}{}
	}

	return map[string]interface{}{
		"proxies":           map[string]interface{}{"rows": proxies, "total": len(proxies)},
		"groups":            map[string]interface{}{"rows": groups},
		"proxyGroups":       proxyGroups,
		"healthCheckConfig": healthSvc.GetConfig(),
		"transportConfig":   transportConfig,
	}, nil
}

// ========== 代理 CRUD ==========

// List 列表查询（支持分页和筛选）
func (s *ProxyPoolService) List(req QueryProxyReq) ([]proxymodel.ProxyPool, int64, error) {
	q := s.DB.Model(&proxymodel.ProxyPool{})
	if req.GroupID != nil {
		q = q.Joins("INNER JOIN biz_proxy_group_rel ON biz_proxy_group_rel.proxy_id = biz_proxy_pool.id").
			Where("biz_proxy_group_rel.group_id = ?", *req.GroupID)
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
	if err := s.DB.First(&p, id).Error; err != nil {
		return nil, err
	}
	return &p, nil
}

// Create 创建代理
func (s *ProxyPoolService) Create(p *proxymodel.ProxyPool) error {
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
	updates["update_time"] = time.Now().UTC()
	if err := s.DB.Model(&proxymodel.ProxyPool{}).Where("id = ?", id).Updates(updates).Error; err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		return s.runtimeSvc.OnProxyChanged(id)
	}
	return nil
}

// Delete 删除代理（同时删除关联，事务保护）
func (s *ProxyPoolService) Delete(id int) error {
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Where("proxy_id = ?", id).Delete(&proxymodel.ProxyGroupRel{}).Error; err != nil {
			return err
		}
		return tx.Delete(&proxymodel.ProxyPool{}, id).Error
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
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Where("proxy_id IN ?", ids).Delete(&proxymodel.ProxyGroupRel{}).Error; err != nil {
			return err
		}
		return tx.Delete(&proxymodel.ProxyPool{}, ids).Error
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
	if err := s.DB.Order("sort ASC, id ASC").Find(&list).Error; err != nil {
		return nil, err
	}
	return list, nil
}

// CreateGroup 创建分组
func (s *ProxyPoolService) CreateGroup(g *proxymodel.ProxyGroup) error {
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
	updates["update_time"] = time.Now().UTC()
	if err := s.DB.Model(&proxymodel.ProxyGroup{}).Where("id = ?", id).Updates(updates).Error; err != nil {
		return err
	}
	if s.runtimeSvc != nil {
		return s.runtimeSvc.OnGroupChanged()
	}
	return nil
}

// DeleteGroup 删除分组（同时删除关联）
func (s *ProxyPoolService) DeleteGroup(id int) error {
	var rels []proxymodel.ProxyGroupRel
	if err := s.DB.Where("group_id = ?", id).Find(&rels).Error; err != nil {
		return err
	}
	if err := s.DB.Where("group_id = ?", id).Delete(&proxymodel.ProxyGroupRel{}).Error; err != nil {
		return err
	}
	if err := s.DB.Delete(&proxymodel.ProxyGroup{}, id).Error; err != nil {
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
	if err := s.DB.Where("proxy_id = ?", proxyID).Find(&rels).Error; err != nil {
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
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Where("proxy_id = ?", proxyID).Delete(&proxymodel.ProxyGroupRel{}).Error; err != nil {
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
	if err := s.DB.Where("proxy_id IN ?", proxyIDs).Find(&rels).Error; err != nil {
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
	err := s.DB.Where("config_key = ?", healthConfigKey).First(&cfg).Error
	if err != nil {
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
	findErr := s.DB.Where("config_key = ?", healthConfigKey).First(&cfg).Error
	if findErr != nil {
		// 不存在则创建
		now := time.Now().UTC()
		cfg = proxymodel.ProxyConfig{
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
		if err := s.DB.Model(&proxymodel.ProxyConfig{}).Where("id = ?", cfg.ID).Updates(map[string]interface{}{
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
