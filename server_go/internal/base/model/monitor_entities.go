package basemodel

import "server_go/pkg/types"

// MonJob 对应 sys_job（对齐 NestJS monitor.entities.ts MonJob）
type MonJob struct {
	JobID          int    `gorm:"column:job_id;primaryKey;autoIncrement" json:"jobId"`
	JobName        string `gorm:"column:job_name;size:64;default:''" json:"jobName"`
	JobGroup       string `gorm:"column:job_group;size:64;default:DEFAULT" json:"jobGroup"`
	InvokeTarget   string `gorm:"column:invoke_target;size:225" json:"invokeTarget"`
	CronExpression string `gorm:"column:cron_expression;size:225;default:''" json:"cronExpression"`
	MisfirePolicy  string `gorm:"column:misfire_policy;size:20;default:3" json:"misfirePolicy"`
	Concurrent     string `gorm:"column:concurrent;size:1;default:1" json:"concurrent"`
	Status         string `gorm:"column:status;size:1;default:0" json:"status"`
	TenantScope    string `gorm:"column:tenant_scope;size:1;default:0" json:"tenantScope"`
	types.SysBaseEntity
}

func (MonJob) TableName() string { return "sys_job" }

// MonJobLog 对应 mon_job_log（对齐 NestJS monitor.entities.ts MonJobLog；仅 createTime，不继承 BaseEntity）
type MonJobLog struct {
	JobLogID      int            `gorm:"column:job_log_id;primaryKey;autoIncrement" json:"jobLogId"`
	JobName       string         `gorm:"column:job_name;size:64" json:"jobName"`
	JobGroup      string         `gorm:"column:job_group;size:64" json:"jobGroup"`
	InvokeTarget  string         `gorm:"column:invoke_target;size:500" json:"invokeTarget"`
	JobMessage    string         `gorm:"column:job_message;size:500" json:"jobMessage"`
	Status        string         `gorm:"column:status;size:1;default:0" json:"status"`
	ExceptionInfo string         `gorm:"column:exception_info;size:2000;default:''" json:"exceptionInfo"`
	CreateTime    types.FlexTime `gorm:"column:create_time;type:datetime" json:"createTime"`
}

func (MonJobLog) TableName() string { return "mon_job_log" }

// SysOperLog 对应 mon_oper_log（对齐 NestJS mon_log_oper.entity.ts）
type SysOperLog struct {
	OperID        int    `gorm:"column:oper_id;primaryKey;autoIncrement" json:"operId"`
	Title         string `gorm:"column:title;size:50" json:"title"`
	BusinessType  string `gorm:"column:business_type;size:1;default:0" json:"businessType"`
	Method        string `gorm:"column:method;size:100" json:"method"`
	RequestMethod string `gorm:"column:request_method;size:10" json:"requestMethod"`
	OperatorType  string `gorm:"column:operator_type;size:1;default:0" json:"operatorType"`
	OperName      string `gorm:"column:oper_name;size:50" json:"operName"`
	DeptName      string `gorm:"column:dept_name;size:50" json:"deptName"`
	OperURL       string `gorm:"column:oper_url;size:255" json:"operUrl"`
	OperIP        string `gorm:"column:oper_ip;size:128" json:"operIp"`
	OperLocation  string `gorm:"column:oper_location;size:255" json:"operLocation"`
	OperParam     string `gorm:"column:oper_param;size:2000" json:"operParam"`
	JSONResult    string `gorm:"column:json_result;size:2000" json:"jsonResult"`
	Status        int    `gorm:"column:status;default:0" json:"status"`
	ErrorMsg      string `gorm:"column:errorMsg;size:2000" json:"errorMsg"`
	OperTime      string `gorm:"column:oper_time" json:"operTime"`
}

func (SysOperLog) TableName() string { return "mon_oper_log" }

// SysLoginLog 对应 mon_logininfor（对齐 NestJS mon_log_logininfor.entity.ts）
type SysLoginLog struct {
	InfoID     int    `gorm:"column:info_id;primaryKey;autoIncrement" json:"infoId"`
	UserName   string `gorm:"column:user_name;size:50" json:"userName"`
	IPAddr     string `gorm:"column:ipaddr;size:128" json:"ipaddr"`
	LoginLoc   string `gorm:"column:login_location;size:255" json:"loginLocation"`
	Browser    string `gorm:"column:browser;size:50" json:"browser"`
	OS         string `gorm:"column:os;size:50" json:"os"`
	Status     string `gorm:"column:status;size:1;default:0" json:"status"`
	Msg        string `gorm:"column:msg;size:255" json:"msg"`
	LoginTime  string `gorm:"column:login_time" json:"loginTime"`
	RiskScore  int    `gorm:"column:risk_score;type:tinyint unsigned;default:0" json:"riskScore"`
	RiskDetail string `gorm:"column:risk_detail;size:255;default:''" json:"riskDetail"`
}

func (SysLoginLog) TableName() string { return "mon_logininfor" }
