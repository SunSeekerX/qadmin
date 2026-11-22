package model

import "server_go/pkg/types"

// ApiAccessLog 访问日志 api_access_log，对齐 NestJS（无 BaseEntity，仅 create_time）
type ApiAccessLog struct {
	ID            int            `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	UserID        int            `gorm:"column:user_id;default:0" json:"userId"`
	RequestMethod string         `gorm:"column:request_method;size:16;default:''" json:"requestMethod"`
	RequestURL    string         `gorm:"column:request_url;size:255;default:''" json:"requestUrl"`
	RequestParams string         `gorm:"column:request_params;type:text" json:"requestParams"`
	UserIP        string         `gorm:"column:user_ip;size:50;default:''" json:"userIp"`
	UserAgent     string         `gorm:"column:user_agent;size:512;default:''" json:"userAgent"`
	Status        int            `gorm:"column:status;default:0" json:"status"`
	ResultCode    int            `gorm:"column:result_code;default:0" json:"resultCode"`
	ResultMsg     string         `gorm:"column:result_msg;size:512;default:''" json:"resultMsg"`
	Duration      int            `gorm:"column:duration;default:0" json:"duration"`
	CreateTime    types.FlexTime `gorm:"column:create_time" json:"createTime"`
}

func (ApiAccessLog) TableName() string { return "api_access_log" }

// ApiErrorLog 错误日志 api_error_log，对齐 NestJS
type ApiErrorLog struct {
	ID                  int            `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	UserID              int            `gorm:"column:user_id;default:0" json:"userId"`
	RequestMethod       string         `gorm:"column:request_method;size:16;default:''" json:"requestMethod"`
	RequestURL          string         `gorm:"column:request_url;size:255;default:''" json:"requestUrl"`
	RequestParams       string         `gorm:"column:request_params;type:text" json:"requestParams"`
	UserIP              string         `gorm:"column:user_ip;size:50;default:''" json:"userIp"`
	UserAgent           string         `gorm:"column:user_agent;size:512;default:''" json:"userAgent"`
	ExceptionName       string         `gorm:"column:exception_name;size:255;default:''" json:"exceptionName"`
	ExceptionMessage    string         `gorm:"column:exception_message;type:text" json:"exceptionMessage"`
	ExceptionStackTrace string         `gorm:"column:exception_stack_trace;type:longtext" json:"exceptionStackTrace"`
	ProcessStatus       string         `gorm:"column:process_status;size:1;default:0" json:"processStatus"`
	CreateTime          types.FlexTime `gorm:"column:create_time" json:"createTime"`
}

func (ApiErrorLog) TableName() string { return "api_error_log" }
