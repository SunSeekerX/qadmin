package service

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strings"
	"time"

	"gorm.io/gorm"
	"gorm.io/gorm/clause"

	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

var dictLog = logger.Named("DictService")


// ========== DictService ==========

type DictService struct {
	DB *gorm.DB
}

func NewDictService(db *gorm.DB) *DictService {
	return &DictService{DB: db}
}

func (s *DictService) ListTypes(dictName, dictType, status, beginTime, endTime string, pageNum, pageSize int) ([]basemodel.SysDictType, int64, error) {
	var list []basemodel.SysDictType
	var total int64
	q := s.DB.Model(&basemodel.SysDictType{})
	if dictName != "" {
		q = q.Where("dict_name LIKE ?", "%"+dictName+"%")
	}
	if dictType != "" {
		q = q.Where("dict_type LIKE ?", "%"+dictType+"%")
	}
	if status != "" {
		q = q.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(beginTime); ok {
		q = q.Where("create_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(endTime); ok {
		q = q.Where("create_time < ?", e)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error
	return list, total, err
}

// 共享版本只阻止在途旧读回填，已缓存的其他字典仍然可用。
// 全量清缓存会连版本键一起删除。重新建代时从 Redis 时间起算，不能复用旧读持有的 0/1。
const dictVersionLua = `local version = redis.call('GET', KEYS[1])
if not version then
  local now = redis.call('TIME')
  version = now[1] .. string.format('%06d', tonumber(now[2]))
  redis.call('SET', KEYS[1], version)
end
if ARGV[1] == 'invalidate' then
  redis.call('INCR', KEYS[1])
  for i = 2, #KEYS do redis.call('DEL', KEYS[i]) end
  return 1
end
return version`

const fillDictLua = `if redis.call('GET', KEYS[1]) ~= ARGV[1] then return 0 end
redis.call('SET', KEYS[2], ARGV[2], 'EX', ARGV[3])
return 1`

// invalidateDictCache 按受影响的字典类型失效共享 Redis 缓存（自动去重并忽略空值）
func (s *DictService) invalidateDictCache(dictTypes ...string) {
	if rds.Client == nil {
		return
	}
	seen := make(map[string]struct{}, len(dictTypes))
	keys := make([]string, 0, len(dictTypes))
	for _, dt := range dictTypes {
		if dt == "" {
			continue
		}
		if _, ok := seen[dt]; ok {
			continue
		}
		seen[dt] = struct{}{}
		keys = append(keys, rediskey.SysDict(dt))
	}
	if len(keys) == 0 {
		return
	}
	if err := s.AdvanceDictVersion(keys...); err != nil {
		dictLog.Warnf("invalidate dict cache failed keys=%v: %v", keys, err)
	}
}

func (s *DictService) AdvanceDictVersion(keys ...string) error {
	return rds.Client.Eval(context.Background(), dictVersionLua, append([]string{rediskey.SysDictVersion}, keys...), "invalidate").Err()
}

func (s *DictService) ListDataByType(dictType string) ([]basemodel.SysDictData, error) {
	// 先查 Redis 缓存（对齐 NestJS/Rust: 命中直接返回不续期，未命中回源 DB 后回填一次）
	ctx := context.Background()
	cacheKey := rediskey.SysDict(dictType)
	var version string
	if rds.Client != nil {
		cached, err := rds.Client.Get(ctx, cacheKey).Result()
		if err == nil && cached != "" {
			var list []basemodel.SysDictData
			if jsonErr := json.Unmarshal([]byte(cached), &list); jsonErr == nil {
				return list, nil
			}
		}
		version, err = rds.Client.Eval(ctx, dictVersionLua, []string{rediskey.SysDictVersion}, "read").Text()
		if err != nil {
			version = ""
		}
	}

	var list []basemodel.SysDictData
	err := s.DB.Table("sys_dict_data AS d").
		Joins("INNER JOIN sys_dict_type AS t ON t.dict_id = d.dict_type_dict_id AND t.status = '0'").
		Where("t.dict_type = ? AND d.status = '0'", dictType).
		Order("d.dict_sort").Find(&list).Error
	if err != nil {
		return nil, err
	}
	for i := range list {
		list[i].DictType = dictType
	}
	if version != "" {
		if data, jsonErr := json.Marshal(list); jsonErr == nil {
			_ = rds.Client.Eval(ctx, fillDictLua, []string{rediskey.SysDictVersion, cacheKey},
				version, data, int64(rediskey.TTLDictCache/time.Second)).Err()
		}
	}
	return list, nil
}

// GetTypeByID 根据 ID 获取字典类型
func (s *DictService) GetTypeByID(dictID int) (*basemodel.SysDictType, error) {
	var dt basemodel.SysDictType
	err := s.DB.Where("dict_id = ?", dictID).First(&dt).Error
	return &dt, err
}

// CreateType 创建字典类型
// dictTypeExists 字典类型是否已存在（excludeID>0 时排除自身，对齐 NestJS findByDictType）
func (s *DictService) dictTypeExists(dictType string, excludeID int) (bool, error) {
	q := s.DB.Model(&basemodel.SysDictType{}).Where("dict_type = ?", dictType)
	if excludeID > 0 {
		q = q.Where("dict_id != ?", excludeID)
	}
	var count int64
	err := q.Count(&count).Error
	return count > 0, err
}

func (s *DictService) CreateType(dt *basemodel.SysDictType) error {
	// 字典类型唯一校验（对齐 NestJS addOrUpdateType）
	if dup, err := s.dictTypeExists(dt.DictType, 0); err != nil {
		return err
	} else if dup {
		return fmt.Errorf("该字典类型已存在，请更换")
	}
	now := time.Now().UTC()
	dt.CreateTime = types.FlexTime{Time: now}
	dt.UpdateTime = types.FlexTime{Time: now}
	if err := s.DB.Create(dt).Error; err != nil {
		return err
	}
	s.invalidateDictCache(dt.DictType)
	return nil
}

// UpdateType 更新字典类型
func (s *DictService) UpdateType(dt *basemodel.SysDictType) error {
	// 字典类型唯一校验（排除自身，对齐 NestJS addOrUpdateType）
	if dup, err := s.dictTypeExists(dt.DictType, dt.DictID); err != nil {
		return err
	} else if dup {
		return fmt.Errorf("该字典类型已存在，请更换")
	}
	var existing basemodel.SysDictType
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Select("dict_type").Where("dict_id = ?", dt.DictID).First(&existing).Error; err != nil && !errors.Is(err, gorm.ErrRecordNotFound) {
			return err
		}
		if err := tx.Model(&basemodel.SysDictType{}).Where("dict_id = ?", dt.DictID).Updates(map[string]interface{}{
			"dict_name":   dt.DictName,
			"dict_type":   dt.DictType,
			"status":      dt.Status,
			"remark":      dt.Remark,
			"update_by":   dt.UpdateBy,
			"update_time": time.Now().UTC(),
		}).Error; err != nil {
			return err
		}
		return nil
	}); err != nil {
		return err
	}
	s.invalidateDictCache(existing.DictType, dt.DictType)
	return nil
}

// DeleteTypes 删除字典类型（对齐 NestJS: 存在字典值时拒绝删除）
func (s *DictService) DeleteTypes(dictIDs []int) error {
	if len(dictIDs) == 0 {
		return nil
	}
	var existing []basemodel.SysDictType
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Select("dict_id", "dict_name", "dict_type").
			Where("dict_id IN ?", dictIDs).Order("dict_id").Find(&existing).Error; err != nil {
			return err
		}
		var inUse []int
		if err := tx.Model(&basemodel.SysDictData{}).Where("dict_type_dict_id IN ?", dictIDs).
			Distinct().Pluck("dict_type_dict_id", &inUse).Error; err != nil {
			return err
		}
		if len(inUse) > 0 {
			used := make(map[int]bool, len(inUse))
			for _, id := range inUse {
				used[id] = true
			}
			var names []string
			for _, item := range existing {
				if used[item.DictID] {
					names = append(names, item.DictName)
				}
			}
			return fmt.Errorf("%s已分配,不能删除", strings.Join(names, ","))
		}
		return tx.Where("dict_id IN ?", dictIDs).Delete(&basemodel.SysDictType{}).Error
	}); err != nil {
		return err
	}
	affected := make([]string, 0, len(existing))
	for _, item := range existing {
		affected = append(affected, item.DictType)
	}
	s.invalidateDictCache(affected...)
	return nil
}

// OptionSelectTypes 获取所有字典类型（用于下拉选项）
func (s *DictService) OptionSelectTypes() ([]basemodel.SysDictType, error) {
	var list []basemodel.SysDictType
	err := s.DB.Order("dict_id").Find(&list).Error
	return list, err
}

// ListData 分页查询字典数据
func (s *DictService) ListData(dictType, dictLabel, status string, pageNum, pageSize int) ([]basemodel.SysDictData, int64, error) {
	var list []basemodel.SysDictData
	var total int64
	q := s.DB.Table("sys_dict_data AS d")
	if dictType != "" {
		q = q.Joins("INNER JOIN sys_dict_type AS t ON t.dict_id = d.dict_type_dict_id").
			Where("t.dict_type = ?", dictType)
	}
	if dictLabel != "" {
		q = q.Where("d.dict_label LIKE ?", "%"+dictLabel+"%")
	}
	if status != "" {
		q = q.Where("d.status = ?", status)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("d.dict_sort").Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error
	if dictType != "" {
		for i := range list {
			list[i].DictType = dictType
		}
	}
	return list, total, err
}

// GetDataByCode 根据 dictCode 获取字典数据（含 dictType 字符串）
func (s *DictService) GetDataByCode(dictCode int) (*basemodel.SysDictData, error) {
	var dd basemodel.SysDictData
	err := s.DB.Where("dict_data = ?", dictCode).First(&dd).Error
	if err != nil {
		return nil, err
	}
	if dd.DictTypeID != nil {
		var dictType string
		s.DB.Table("sys_dict_type").Select("dict_type").Where("dict_id = ?", *dd.DictTypeID).Take(&dictType)
		dd.DictType = dictType
	}
	return &dd, nil
}

// CreateData 创建字典数据（前端传 dictType 字符串，转为 FK）
// dictDataExists 同字典类型下数据键值是否已存在（excludeCode>0 时排除自身，对齐 NestJS getDictDataByTypeOrValue）
func (s *DictService) dictDataExists(dictTypeID *int, dictValue string, excludeCode int) (bool, error) {
	q := s.DB.Model(&basemodel.SysDictData{}).Where("dict_value = ?", dictValue)
	if dictTypeID != nil {
		q = q.Where("dict_type_dict_id = ?", *dictTypeID)
	}
	if excludeCode > 0 {
		q = q.Where("dict_data != ?", excludeCode)
	}
	var count int64
	err := q.Count(&count).Error
	return count > 0, err
}

func (s *DictService) CreateData(dd *basemodel.SysDictData) error {
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		writer := NewDictService(tx)
		if err := writer.resolveDictTypeFK(dd); err != nil {
			return err
		}
		// 字典类型必填（对齐 NestJS dictType 必填；防 orphan 数据 + 保证唯一校验按类型隔离）
		if dd.DictTypeID == nil {
			return fmt.Errorf("字典类型不能为空")
		}
		// 数据键值唯一校验（对齐 NestJS addOrUpdateDictData）
		if dup, err := writer.dictDataExists(dd.DictTypeID, dd.DictValue, 0); err != nil {
			return err
		} else if dup {
			return fmt.Errorf("该数据键值已存在，请更换")
		}
		now := time.Now().UTC()
		dd.CreateTime = types.FlexTime{Time: now}
		dd.UpdateTime = types.FlexTime{Time: now}
		return tx.Create(dd).Error
	}); err != nil {
		return err
	}
	s.invalidateDictCache(dd.DictType)
	return nil
}

// UpdateData 更新字典数据
func (s *DictService) UpdateData(dd *basemodel.SysDictData) error {
	var oldDictType, newDictType string
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		writer := NewDictService(tx)
		// 先排他锁定数据行，再共享锁定归属类型，反向移动不互相等待类型写锁。
		var old basemodel.SysDictData
		if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Select("dict_type_dict_id").
			Where("dict_data = ?", dd.DictCode).Take(&old).Error; err != nil {
			return err
		}
		if old.DictTypeID != nil {
			if err := tx.Clauses(clause.Locking{Strength: "SHARE"}).Table("sys_dict_type").Select("dict_type").
				Where("dict_id = ?", *old.DictTypeID).Take(&oldDictType).Error; err != nil && !errors.Is(err, gorm.ErrRecordNotFound) {
				return err
			}
		}
		if err := writer.resolveDictTypeFK(dd); err != nil {
			return err
		}
		// 数据键值唯一校验（排除自身，对齐 NestJS addOrUpdateDictData）
		if dup, err := writer.dictDataExists(dd.DictTypeID, dd.DictValue, dd.DictCode); err != nil {
			return err
		} else if dup {
			return fmt.Errorf("该数据键值已存在，请更换")
		}
		updates := map[string]interface{}{
			"dict_label":        dd.DictLabel,
			"dict_value":        dd.DictValue,
			"dict_sort":         dd.DictSort,
			"dict_type_dict_id": dd.DictTypeID,
			"css_class":         dd.CSSClass,
			"list_class":        dd.ListClass,
			"is_default":        dd.IsDefault,
			"status":            dd.Status,
			"update_time":       time.Now().UTC(),
		}
		if dd.Remark != "" {
			updates["remark"] = dd.Remark
		}
		newDictType = dd.DictType
		if newDictType == "" && dd.DictTypeID != nil {
			if err := tx.Clauses(clause.Locking{Strength: "SHARE"}).Table("sys_dict_type").Select("dict_type").
				Where("dict_id = ?", *dd.DictTypeID).Take(&newDictType).Error; err != nil {
				return err
			}
		}
		return tx.Model(&basemodel.SysDictData{}).Where("dict_data = ?", dd.DictCode).Updates(updates).Error
	}); err != nil {
		return err
	}
	s.invalidateDictCache(oldDictType, newDictType)
	return nil
}

// resolveDictTypeFK 从 DictType 字符串解析 FK（dictType 有值时总是重新解析）
func (s *DictService) resolveDictTypeFK(dd *basemodel.SysDictData) error {
	if dd.DictType != "" {
		var dictID int
		if err := s.DB.Clauses(clause.Locking{Strength: "SHARE"}).Table("sys_dict_type").Select("dict_id").Where("dict_type = ?", dd.DictType).Take(&dictID).Error; err != nil {
			return fmt.Errorf("字典类型不存在: %s", dd.DictType)
		}
		dd.DictTypeID = &dictID
	}
	return nil
}

// DeleteData 删除字典数据
func (s *DictService) DeleteData(dictCodes []int) error {
	if len(dictCodes) == 0 {
		return nil
	}
	var affectedTypes []string
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Table("sys_dict_data AS d").
			Joins("INNER JOIN sys_dict_type AS t ON t.dict_id = d.dict_type_dict_id").
			Select("t.dict_type").
			Where("d.dict_data IN ?", dictCodes).
			Pluck("t.dict_type", &affectedTypes).Error; err != nil {
			return err
		}
		if err := tx.Where("dict_data IN ?", dictCodes).Delete(&basemodel.SysDictData{}).Error; err != nil {
			return err
		}
		return nil
	}); err != nil {
		return err
	}
	s.invalidateDictCache(affectedTypes...)
	return nil
}


// scanDelKeys SCAN 匹配并批量删除（禁用 KEYS，对齐项目规范）。用于跨后端共享缓存失效
func scanDelKeys(pattern string) {
	ctx := context.Background()
	var cursor uint64
	for {
		keys, next, err := rds.Client.Scan(ctx, cursor, pattern, 100).Result()
		if err != nil {
			return
		}
		if len(keys) > 0 {
			rds.Client.Del(ctx, keys...)
		}
		cursor = next
		if cursor == 0 {
			return
		}
	}
}

// RefreshCache 递增字典版本并清理共享 Redis 字典缓存（qadmin:sys:dict:*）
func (s *DictService) RefreshCache() error {
	if err := s.AdvanceDictVersion(); err != nil {
		return err
	}
	scanDelKeys(rediskey.SysDictPattern)
	return nil
}
