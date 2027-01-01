package file

import (
	"errors"
	"sync"
	"time"

	"github.com/google/uuid"
	"gorm.io/gorm"

	"server_go/internal/base/file/model"
	"server_go/pkg/types"
	"server_go/pkg/uploadguard"
	"server_go/pkg/utils"
)

// FileService 文件管理服务，对齐 NestJS FileService（上传/下载/记录 + 存储配置）
type FileService struct {
	DB *gorm.DB

	mu          sync.RWMutex
	masterCache *model.FileConfig // L1 缓存主配置，配置变更时清空
}

func NewFileService(db *gorm.DB) *FileService { return &FileService{DB: db} }

func (s *FileService) clearCache() {
	s.mu.Lock()
	s.masterCache = nil
	s.mu.Unlock()
}

// GetMasterConfig 取主存储配置（带 L1 缓存）
func (s *FileService) GetMasterConfig() (*model.FileConfig, error) {
	s.mu.RLock()
	c := s.masterCache
	s.mu.RUnlock()
	if c != nil {
		return c, nil
	}
	var cfg model.FileConfig
	if err := s.DB.Where("master = '1'").First(&cfg).Error; err != nil {
		return nil, errors.New("未配置主文件存储，请先在文件配置中设置主配置")
	}
	s.mu.Lock()
	s.masterCache = &cfg
	s.mu.Unlock()
	return &cfg, nil
}

// Upload 上传：先做扩展名/魔数/大小安全校验，再走主配置按日期+UUID 生成安全 key，落存储 + 记录
func (s *FileService) Upload(originalName string, content []byte, _mime string, _size int, operator string) (*model.FileRecord, error) {
	vf, err := uploadguard.ValidateRawBytes(originalName, content, uploadguard.KindCommon, uploadguard.MaxUploadSize)
	if err != nil {
		return nil, err
	}
	cfg, err := s.GetMasterConfig()
	if err != nil {
		return nil, err
	}
	storagePath := time.Now().UTC().Format("2006/01/02") + "/" + uuid.NewString() + vf.Ext
	url, err := createStorage(cfg.Storage, cfg.Config).Upload(storagePath, vf.Content, vf.SafeMIME)
	if err != nil {
		return nil, err
	}
	now := time.Now().UTC()
	rec := model.FileRecord{
		ConfigID: cfg.ID, Name: vf.OriginalName, Path: storagePath, URL: url, Type: vf.SafeMIME, Size: len(vf.Content),
	}
	rec.CreateBy, rec.UpdateBy = operator, operator
	rec.CreateTime = types.FlexTime{Time: now}
	rec.UpdateTime = types.FlexTime{Time: now}
	if err := s.DB.Create(&rec).Error; err != nil {
		return nil, err
	}
	return &rec, nil
}

// GetContent 下载：取记录对应存储的内容
func (s *FileService) GetContent(id int) (*model.FileRecord, []byte, error) {
	var rec model.FileRecord
	if err := s.DB.Where("id = ?", id).First(&rec).Error; err != nil {
		return nil, nil, errors.New("文件不存在")
	}
	var cfg model.FileConfig
	if err := s.DB.Where("id = ?", rec.ConfigID).First(&cfg).Error; err != nil {
		return nil, nil, errors.New("文件存储配置不存在")
	}
	content, err := createStorage(cfg.Storage, cfg.Config).GetContent(rec.Path)
	if err != nil {
		return nil, nil, err
	}
	return &rec, content, nil
}

func (s *FileService) FileList(name string, skip, take int) ([]model.FileRecord, int64, error) {
	var rows []model.FileRecord
	var total int64
	q := s.DB.Model(&model.FileRecord{})
	if name != "" {
		q = q.Where("name LIKE ?", "%"+name+"%")
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("id DESC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

// DeleteFile 删除文件：先删存储再删记录
func (s *FileService) DeleteFile(ids []int) error {
	var records []model.FileRecord
	if err := s.DB.Where("id IN ?", ids).Find(&records).Error; err != nil {
		return err
	}
	configIDs := map[int]bool{}
	for _, r := range records {
		configIDs[r.ConfigID] = true
	}
	idList := make([]int, 0, len(configIDs))
	for id := range configIDs {
		idList = append(idList, id)
	}
	var configs []model.FileConfig
	s.DB.Where("id IN ?", idList).Find(&configs)
	configMap := map[int]model.FileConfig{}
	for _, c := range configs {
		configMap[c.ID] = c
	}
	for _, r := range records {
		if c, ok := configMap[r.ConfigID]; ok {
			_ = createStorage(c.Storage, c.Config).Delete(r.Path)
		}
	}
	return s.DB.Where("id IN ?", ids).Delete(&model.FileRecord{}).Error
}

// ========== 存储配置 ==========

func (s *FileService) AddConfig(c *model.FileConfig, operator string) error {
	if c.Master == "" {
		c.Master = "0"
	}
	now := time.Now().UTC()
	c.CreateBy, c.UpdateBy = operator, operator
	c.CreateTime = types.FlexTime{Time: now}
	c.UpdateTime = types.FlexTime{Time: now}
	if err := s.DB.Create(c).Error; err != nil {
		return err
	}
	s.clearCache()
	return nil
}

func (s *FileService) UpdateConfig(c *model.FileConfig, operator string) error {
	var exist model.FileConfig
	if err := s.DB.Where("id = ?", c.ID).First(&exist).Error; err != nil {
		return errors.New("存储配置不存在")
	}
	cfg := mergeConfigSecrets(c.Config, exist.Config)
	if err := s.DB.Model(&model.FileConfig{}).Where("id = ?", c.ID).Updates(map[string]any{
		"name": c.Name, "storage": c.Storage, "config": cfg, "master": c.Master,
		"update_by": operator, "update_time": time.Now().UTC(),
	}).Error; err != nil {
		return err
	}
	s.clearCache()
	return nil
}

// SetMaster 设为主配置：清掉其他主标记，仅此一个为主
func (s *FileService) SetMaster(id int) error {
	var exist model.FileConfig
	if err := s.DB.Where("id = ?", id).First(&exist).Error; err != nil {
		return errors.New("存储配置不存在")
	}
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		now := time.Now().UTC()
		if err := tx.Model(&model.FileConfig{}).Where("master = '1'").Updates(map[string]any{"master": "0", "update_time": now}).Error; err != nil {
			return err
		}
		return tx.Model(&model.FileConfig{}).Where("id = ?", id).Updates(map[string]any{"master": "1", "update_time": now}).Error
	})
	if err != nil {
		return err
	}
	s.clearCache()
	return nil
}

func (s *FileService) DeleteConfig(ids []int) error {
	if err := s.DB.Where("id IN ?", ids).Delete(&model.FileConfig{}).Error; err != nil {
		return err
	}
	s.clearCache()
	return nil
}

func (s *FileService) ConfigList(name string, skip, take int) ([]model.FileConfig, int64, error) {
	var rows []model.FileConfig
	var total int64
	q := s.DB.Model(&model.FileConfig{})
	if name != "" {
		q = q.Where("name LIKE ?", "%"+name+"%")
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	if err := q.Order("create_time ASC").Offset(skip).Limit(take).Find(&rows).Error; err != nil {
		return nil, 0, err
	}
	// 出参打码 config 内密钥子键
	for i := range rows {
		rows[i].Config = maskConfig(rows[i].Config)
	}
	return rows, total, nil
}

// maskConfig config 内密钥子键出参打码
func maskConfig(c types.JSONMap) types.JSONMap {
	if c == nil {
		return c
	}
	out := types.JSONMap{}
	for k, v := range c {
		out[k] = v
	}
	for _, key := range []string{"accessKey", "secretKey", "password"} {
		if _, ok := out[key]; ok {
			out[key] = "******"
		}
	}
	return out
}

// mergeConfigSecrets 更新时 config 内密钥子键若留空/打码值，保持原值不覆盖
func mergeConfigSecrets(incoming, existing types.JSONMap) types.JSONMap {
	out := types.JSONMap{}
	for k, v := range incoming {
		out[k] = v
	}
	for _, key := range []string{"accessKey", "secretKey", "password"} {
		if isMaskedOrEmptyVal(out[key]) {
			if existing != nil {
				out[key] = existing[key]
			}
		}
	}
	return out
}

func isMaskedOrEmptyVal(v any) bool {
	s, ok := v.(string)
	if !ok {
		return v == nil
	}
	return utils.IsMaskedOrEmpty(s)
}
