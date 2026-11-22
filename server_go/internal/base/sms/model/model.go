package model

import "server_go/pkg/types"

// SmsChannel 短信渠道 sms_channel，对齐 NestJS SmsChannel
type SmsChannel struct {
	ID        int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Signature string `gorm:"column:signature;size:64;default:''" json:"signature"`
	Code      string `gorm:"column:code;size:32" json:"code"`
	APIURL    string `gorm:"column:api_url;size:255;default:''" json:"apiUrl"`
	APIKey    string `gorm:"column:api_key;size:128;default:''" json:"apiKey"`
	APISecret string `gorm:"column:api_secret;size:256;default:''" json:"apiSecret"`
	Status    string `gorm:"column:status;size:1;default:0" json:"status"`
	types.SysBaseEntity
}

func (SmsChannel) TableName() string { return "sms_channel" }

// SmsTemplate 短信模板 sms_template，对齐 NestJS SmsTemplate
type SmsTemplate struct {
	ID            int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Code          string `gorm:"column:code;size:64" json:"code"`
	Name          string `gorm:"column:name;size:64;default:''" json:"name"`
	Content       string `gorm:"column:content;type:text" json:"content"`
	APITemplateID string `gorm:"column:api_template_id;size:64;default:''" json:"apiTemplateId"`
	ChannelID     int    `gorm:"column:channel_id;default:0" json:"channelId"`
	Status        string `gorm:"column:status;size:1;default:0" json:"status"`
	types.SysBaseEntity
}

func (SmsTemplate) TableName() string { return "sms_template" }

// SmsLog 短信日志 sms_log，对齐 NestJS SmsLog（无 BaseEntity，仅 create_time）
type SmsLog struct {
	ID           int            `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	ChannelID    int            `gorm:"column:channel_id;default:0" json:"channelId"`
	TemplateID   int            `gorm:"column:template_id;default:0" json:"templateId"`
	TemplateCode string         `gorm:"column:template_code;size:64;default:''" json:"templateCode"`
	Mobile       string         `gorm:"column:mobile;size:20;default:''" json:"mobile"`
	Content      string         `gorm:"column:content;type:text" json:"content"`
	Params       string         `gorm:"column:params;type:text" json:"params"`
	SendStatus   string         `gorm:"column:send_status;size:1;default:0" json:"sendStatus"`
	ErrorMsg     string         `gorm:"column:error_msg;size:512;default:''" json:"errorMsg"`
	CreateTime   types.FlexTime `gorm:"column:create_time" json:"createTime"`
}

func (SmsLog) TableName() string { return "sms_log" }
