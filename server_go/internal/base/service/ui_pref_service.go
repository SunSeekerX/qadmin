package service

import (
	"encoding/json"
	"maps"
	"sort"
	"strconv"
	"time"

	"gorm.io/gorm"
	"gorm.io/gorm/clause"

	basemodel "server_go/internal/base/model"
	"server_go/pkg/logger"
)

const (
	MinPageSize     = 1
	DefaultPageSize = 10
	MaxPageSize     = 1000
)

var DefaultPageSizes = []int{10, 20, 30, 50, 100, 200, 300, 500, 1000}

var uiPrefLog = logger.Named("UiPrefService")

// NormalizePageParams 归一化列表分页查询参数（与 Rust/NestJS 共享 1..=1000 上限契约）
func NormalizePageParams(pageNum, pageSize int) (int, int) {
	if pageNum < 1 {
		pageNum = 1
	}
	if pageSize < MinPageSize {
		pageSize = DefaultPageSize
	} else if pageSize > MaxPageSize {
		pageSize = MaxPageSize
	}
	return pageNum, pageSize
}

// ParsePageSizes 解析分页挡位 JSON 数组（sys_config 全局配置或用户自定义列）
// DB 值是系统边界：解析失败/格式非法/超出约定上限返回 nil，由前端用默认挡位兜底
func ParsePageSizes(configValue string) []int {
	var sizes []int
	if err := json.Unmarshal([]byte(configValue), &sizes); err != nil {
		return nil
	}
	if len(sizes) == 0 {
		return nil
	}
	for _, size := range sizes {
		if size < MinPageSize || size > MaxPageSize {
			return nil
		}
	}
	return sizes
}

// NormalizePaginationSize 按支持挡位归一化单个分页偏好值：非法值返回 false，超出支持范围显式纠正为合法挡位
func NormalizePaginationSize(size int, allowedSizes []int) (int, bool) {
	if size < MinPageSize {
		return 0, false
	}
	source := allowedSizes
	if len(source) == 0 {
		source = DefaultPageSizes
	}
	tiers := make([]int, 0, len(source))
	for _, item := range source {
		if item >= MinPageSize && item <= MaxPageSize {
			tiers = append(tiers, item)
		}
	}
	if len(tiers) == 0 {
		tiers = append(tiers, DefaultPageSizes...)
	}
	sort.Ints(tiers)
	dedup := tiers[:0]
	for _, item := range tiers {
		if len(dedup) == 0 || dedup[len(dedup)-1] != item {
			dedup = append(dedup, item)
		}
	}
	for _, tier := range dedup {
		if tier == size {
			return size, true
		}
	}
	upper := dedup[len(dedup)-1]
	if size > upper {
		return upper, true
	}
	for i := len(dedup) - 1; i >= 0; i-- {
		if dedup[i] <= size {
			return dedup[i], true
		}
	}
	return dedup[0], true
}

// NormalizePaginationMap 归一化分页偏好映射，过滤非法值并显式纠正超范围偏好
func NormalizePaginationMap(prefMap map[string]int, allowedSizes []int) map[string]int {
	normalized := make(map[string]int, len(prefMap))
	for key, size := range prefMap {
		if valid, ok := NormalizePaginationSize(size, allowedSizes); ok {
			normalized[key] = valid
		}
	}
	return normalized
}

// ParsePaginationMap 解析 {位置key: pageSize} JSON（解析失败打日志返回空映射）
func ParsePaginationMap(raw *string, owner string) map[string]int {
	prefMap := map[string]int{}
	if raw == nil || *raw == "" {
		return prefMap
	}
	if err := json.Unmarshal([]byte(*raw), &prefMap); err != nil {
		uiPrefLog.Errorf("分页偏好 JSON 解析失败 %s: %+v", owner, err)
	}
	return prefMap
}

// UiPrefService 后台用户界面偏好（sys_ui_pref）— 对应 NestJS SysUiPrefService
// [人工决策-2026-06-11 17:31:00] 仅服务后台 SysUser；其他业务用户偏好在各自业务域 service 实现
type UiPrefService struct {
	DB *gorm.DB
}

func NewUiPrefService(db *gorm.DB) *UiPrefService {
	return &UiPrefService{DB: db}
}

// GetPagination 读取用户分页偏好映射 {位置key: pageSize}
func (s *UiPrefService) GetPagination(userID int) (map[string]int, []int, error) {
	var tiers []int
	values, err := s.changePagination(userID, false, func(tx *gorm.DB, values map[string]int) (map[string]int, error) {
		// 等到偏好锁后才读权威档位，避免旧快照纠正用户新保存的值。
		raw, err := NewConfigService(tx).GetByKey("pagination_page_sizes_admin")
		if err != nil {
			return nil, err
		}
		tiers = ParsePageSizes(raw)
		return NormalizePaginationMap(values, tiers), nil
	})
	return values, tiers, err
}

// SetPagination 保存单个位置选择的 pageSize（读-改-写整张 JSON 映射）
func (s *UiPrefService) SetPagination(userID int, key string, size int) error {
	_, err := s.changePagination(userID, true, func(_ *gorm.DB, values map[string]int) (map[string]int, error) {
		values[key] = size
		return values, nil
	})
	return err
}

// 读取纠正与用户主动保存共用行锁，避免回写覆盖另一位置的最新选择。
func (s *UiPrefService) changePagination(userID int, mayInsert bool, change func(*gorm.DB, map[string]int) (map[string]int, error)) (map[string]int, error) {
	var result map[string]int
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		// 首次保存还没有偏好行，跨端先锁同一用户，避免两个位置同时插入。
		if mayInsert {
			if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Select("user_id").
				Where("user_id = ?", userID).Take(&basemodel.SysUser{}).Error; err != nil {
				return err
			}
		}
		var row basemodel.SysUiPref
		err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Where("user_id = ?", userID).First(&row).Error
		if err != nil && err != gorm.ErrRecordNotFound {
			return err
		}
		before := ParsePaginationMap(row.Pagination, "admin:"+strconv.Itoa(userID))
		if before == nil {
			before = map[string]int{}
		}
		var changeErr error
		result, changeErr = change(tx, maps.Clone(before))
		if changeErr != nil {
			return changeErr
		}
		if maps.Equal(before, result) {
			return nil
		}
		payload, _ := json.Marshal(result)
		value := string(payload)
		if err == gorm.ErrRecordNotFound {
			return tx.Create(&basemodel.SysUiPref{UserID: userID, Pagination: &value}).Error
		}
		return tx.Model(&row).Updates(map[string]any{"pagination": value, "update_time": time.Now().UTC()}).Error
	})
	return result, err
}
