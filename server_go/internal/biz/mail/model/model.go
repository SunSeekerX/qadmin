package model

import "server_go/pkg/types"

// MailAccount 邮箱账号 mail_account，对齐 NestJS MailAccount
type MailAccount struct {
	ID       int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Name     string `gorm:"column:name;size:64;default:''" json:"name"`
	Mail     string `gorm:"column:mail;size:128" json:"mail"`
	Username string `gorm:"column:username;size:128;default:''" json:"username"`
	Password string `gorm:"column:password;size:256;default:''" json:"password"`
	Host     string `gorm:"column:host;size:128;default:''" json:"host"`
	Port     int    `gorm:"column:port;default:465" json:"port"`
	SSL      string `gorm:"column:ssl;size:1;default:1" json:"ssl"`
	Status   string `gorm:"column:status;size:1;default:0" json:"status"`
	types.SysBaseEntity
}

func (MailAccount) TableName() string { return "mail_account" }

// MailTemplate 邮件模板 mail_template，对齐 NestJS MailTemplate
type MailTemplate struct {
	ID        int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Code      string `gorm:"column:code;size:64" json:"code"`
	Name      string `gorm:"column:name;size:64;default:''" json:"name"`
	Nickname  string `gorm:"column:nickname;size:64;default:''" json:"nickname"`
	Title     string `gorm:"column:title;size:255;default:''" json:"title"`
	Content   string `gorm:"column:content;type:text" json:"content"`
	AccountID int    `gorm:"column:account_id;default:0" json:"accountId"`
	Status    string `gorm:"column:status;size:1;default:0" json:"status"`
	types.SysBaseEntity
}

func (MailTemplate) TableName() string { return "mail_template" }

// MailLog 邮件日志 mail_log，对齐 NestJS MailLog（无 BaseEntity，仅 create_time）
type MailLog struct {
	ID           int            `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	AccountID    int            `gorm:"column:account_id;default:0" json:"accountId"`
	TemplateID   int            `gorm:"column:template_id;default:0" json:"templateId"`
	TemplateCode string         `gorm:"column:template_code;size:64;default:''" json:"templateCode"`
	ToMail       string         `gorm:"column:to_mail;size:128;default:''" json:"toMail"`
	Title        string         `gorm:"column:title;size:255;default:''" json:"title"`
	Content      string         `gorm:"column:content;type:text" json:"content"`
	SendStatus   string         `gorm:"column:send_status;size:1;default:0" json:"sendStatus"`
	ErrorMsg     string         `gorm:"column:error_msg;size:512;default:''" json:"errorMsg"`
	CreateTime   types.FlexTime `gorm:"column:create_time" json:"createTime"`
}

func (MailLog) TableName() string { return "mail_log" }
