package sms

import (
	"encoding/json"
	"errors"
	"fmt"
	"regexp"
	"sort"
	"strings"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/sms/model"
	"server_go/pkg/types"
)

// SmsService 短信服务，对齐 NestJS SmsService（渠道/模板/日志 + 发信）
type SmsService struct{ DB *gorm.DB }

func NewSmsService(db *gorm.DB) *SmsService { return &SmsService{DB: db} }

var placeholderRe = regexp.MustCompile(`\{(\w+)\}`)

func render(content string, params map[string]any) string {
	if params == nil {
		return content
	}
	return placeholderRe.ReplaceAllStringFunc(content, func(m string) string {
		key := m[1 : len(m)-1]
		if v, ok := params[key]; ok {
			return fmt.Sprintf("%v", v)
		}
		return m
	})
}

func normalizeParams(params map[string]any) map[string]any {
	if params == nil {
		return nil
	}
	orderedKeys := extractOrderedKeys(params)
	normalized := make(map[string]any, len(params)+1)
	for key, value := range params {
		normalized[key] = value
	}
	normalized["__orderedKeys"] = orderedKeys
	return normalized
}

func extractOrderedKeys(params map[string]any) []string {
	if raw, ok := params["__orderedKeys"].([]any); ok && len(raw) > 0 {
		keys := make([]string, 0, len(raw))
		for _, value := range raw {
			key, ok := value.(string)
			if !ok || key == "" {
				continue
			}
			if _, exists := params[key]; exists {
				keys = append(keys, key)
			}
		}
		if len(keys) > 0 {
			return keys
		}
	}
	if raw, ok := params["__orderedKeys"].([]string); ok && len(raw) > 0 {
		keys := make([]string, 0, len(raw))
		for _, key := range raw {
			if key == "" {
				continue
			}
			if _, exists := params[key]; exists {
				keys = append(keys, key)
			}
		}
		if len(keys) > 0 {
			return keys
		}
	}
	keys := make([]string, 0, len(params))
	for key := range params {
		if key == "__orderedKeys" {
			continue
		}
		keys = append(keys, key)
	}
	sort.Strings(keys)
	return keys
}

func stripOrderMeta(params map[string]any) map[string]any {
	if params == nil {
		return nil
	}
	cleaned := make(map[string]any, len(params))
	for key, value := range params {
		if key == "__orderedKeys" {
			continue
		}
		cleaned[key] = value
	}
	return cleaned
}

func isMaskedOrEmpty(s string) bool { return s == "" || strings.Trim(s, "*") == "" }

// SendSms 按模板编码发短信，落发送日志，返回结果
func (s *SmsService) SendSms(mobile, templateCode string, params map[string]any) (SendResult, error) {
	params = normalizeParams(params)
	var tpl model.SmsTemplate
	if err := s.DB.Where("code = ? AND status = '0'", templateCode).First(&tpl).Error; err != nil {
		return SendResult{}, errors.New("短信模板不存在或已停用")
	}
	var channel model.SmsChannel
	if err := s.DB.Where("id = ? AND status = '0'", tpl.ChannelID).First(&channel).Error; err != nil {
		return SendResult{}, errors.New("短信渠道不存在或已停用")
	}
	content := render(tpl.Content, params)
	var paramsStr string
	if params != nil {
		b, _ := json.Marshal(stripOrderMeta(params))
		paramsStr = string(b)
	}
	result := safeSend(&channel, mobile, content, tpl.APITemplateID, params)
	log := model.SmsLog{
		ChannelID: channel.ID, TemplateID: tpl.ID, TemplateCode: templateCode,
		Mobile: mobile, Content: content, Params: paramsStr,
		CreateTime: types.FlexTime{Time: time.Now().UTC()},
	}
	if result.Success {
		log.SendStatus = "1"
	} else {
		log.SendStatus = "2"
	}
	log.ErrorMsg = truncate(result.Error, 512)
	if err := s.DB.Create(&log).Error; err != nil {
		return result, err
	}
	return result, nil
}

func safeSend(channel *model.SmsChannel, mobile, content, apiTemplateID string, params map[string]any) (res SendResult) {
	defer func() {
		if r := recover(); r != nil {
			res = SendResult{Error: fmt.Sprintf("%v", r)}
		}
	}()
	return CreateSender(channel.Code).Send(channel, mobile, content, apiTemplateID, params)
}

// ========== 渠道 ==========

func (s *SmsService) AddChannel(c *model.SmsChannel, operator string) error {
	now := time.Now().UTC()
	c.CreateBy, c.UpdateBy = operator, operator
	c.CreateTime = types.FlexTime{Time: now}
	c.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(c).Error
}

func (s *SmsService) UpdateChannel(c *model.SmsChannel, operator string) error {
	exist, err := s.FindChannelByID(c.ID)
	if err != nil {
		return err
	}
	if exist == nil {
		return errors.New("渠道不存在")
	}
	apiKey := c.APIKey
	if isMaskedOrEmpty(apiKey) {
		apiKey = exist.APIKey
	}
	apiSecret := c.APISecret
	if isMaskedOrEmpty(apiSecret) {
		apiSecret = exist.APISecret
	}
	return s.DB.Model(&model.SmsChannel{}).Where("id = ?", c.ID).Updates(map[string]any{
		"signature": c.Signature, "code": c.Code, "api_url": c.APIURL,
		"api_key": apiKey, "api_secret": apiSecret, "status": c.Status,
		"update_by": operator, "update_time": time.Now().UTC(),
	}).Error
}

func (s *SmsService) DeleteChannel(ids []int) error {
	return s.DB.Where("id IN ?", ids).Delete(&model.SmsChannel{}).Error
}

func (s *SmsService) ChannelList(signature, status string, skip, take int) ([]model.SmsChannel, int64, error) {
	var rows []model.SmsChannel
	var total int64
	q := s.DB.Model(&model.SmsChannel{})
	if signature != "" {
		q = q.Where("signature LIKE ?", "%"+signature+"%")
	}
	if status != "" {
		q = q.Where("status = ?", status)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("create_time ASC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

func (s *SmsService) ChannelEnabledList() ([]map[string]any, error) {
	var rows []model.SmsChannel
	if err := s.DB.Select("id", "signature", "code").Where("status = '0'").Order("create_time ASC").Find(&rows).Error; err != nil {
		return nil, err
	}
	out := make([]map[string]any, 0, len(rows))
	for _, c := range rows {
		out = append(out, map[string]any{"id": c.ID, "signature": c.Signature, "code": c.Code})
	}
	return out, nil
}

func (s *SmsService) FindChannelByID(id int) (*model.SmsChannel, error) {
	var c model.SmsChannel
	if err := s.DB.Where("id = ?", id).First(&c).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, nil
		}
		return nil, err
	}
	return &c, nil
}

// ========== 模板 ==========

func (s *SmsService) AddTemplate(t *model.SmsTemplate, operator string) error {
	var exist model.SmsTemplate
	if err := s.DB.Where("code = ?", t.Code).First(&exist).Error; err == nil {
		return errors.New("模板编码已存在")
	} else if !errors.Is(err, gorm.ErrRecordNotFound) {
		return err
	}
	now := time.Now().UTC()
	t.CreateBy, t.UpdateBy = operator, operator
	t.CreateTime = types.FlexTime{Time: now}
	t.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(t).Error
}

func (s *SmsService) UpdateTemplate(t *model.SmsTemplate, operator string) error {
	var exist model.SmsTemplate
	if err := s.DB.Where("id = ?", t.ID).First(&exist).Error; err != nil {
		return errors.New("模板不存在")
	}
	return s.DB.Model(&model.SmsTemplate{}).Where("id = ?", t.ID).Updates(map[string]any{
		"code": t.Code, "name": t.Name, "content": t.Content, "api_template_id": t.APITemplateID,
		"channel_id": t.ChannelID, "status": t.Status, "update_by": operator, "update_time": time.Now().UTC(),
	}).Error
}

func (s *SmsService) DeleteTemplate(ids []int) error {
	return s.DB.Where("id IN ?", ids).Delete(&model.SmsTemplate{}).Error
}

func (s *SmsService) TemplateList(code, status string, skip, take int) ([]model.SmsTemplate, int64, error) {
	var rows []model.SmsTemplate
	var total int64
	q := s.DB.Model(&model.SmsTemplate{})
	if code != "" {
		q = q.Where("code LIKE ?", "%"+code+"%")
	}
	if status != "" {
		q = q.Where("status = ?", status)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("create_time ASC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

func (s *SmsService) FindTemplateByID(id int) (*model.SmsTemplate, error) {
	var t model.SmsTemplate
	if err := s.DB.Where("id = ?", id).First(&t).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, nil
		}
		return nil, err
	}
	return &t, nil
}

// ========== 日志 ==========

func (s *SmsService) LogList(mobile, sendStatus string, skip, take int) ([]model.SmsLog, int64, error) {
	var rows []model.SmsLog
	var total int64
	q := s.DB.Model(&model.SmsLog{})
	if mobile != "" {
		q = q.Where("mobile LIKE ?", "%"+mobile+"%")
	}
	if sendStatus != "" {
		q = q.Where("send_status = ?", sendStatus)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("id DESC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

func truncate(s string, n int) string {
	if len(s) <= n {
		return s
	}
	return s[:n]
}
