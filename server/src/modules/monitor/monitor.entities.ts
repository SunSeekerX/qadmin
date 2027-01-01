// 监控模块实体聚合，DTO 见 monitor.dto.ts
// [人工决策-2026-06-20 12:37:04] 见 system.entities.ts 同批次说明

import { Type } from 'class-transformer'
import { IsNumber, IsOptional, IsString } from 'class-validator'
import { Column, CreateDateColumn, Entity, Index, PrimaryColumn, PrimaryGeneratedColumn } from 'typeorm'

import { BaseEntity } from 'src/common/base_entity'
import { Excel } from 'src/modules/common/excel.decorator'
import type { FrontendConfig } from './frontend_observability_rules'
import type { AlertRow } from './frontend_observability.service'

// Platform monitoring controls are intentionally not TenantBaseEntity.
@Entity({ name: 'mon_api_access_config' })
export class ApiAccessConfigEntity extends BaseEntity {
  @PrimaryColumn({ type: 'tinyint', unsigned: true }) id: number
  @Column({ type: 'text' }) value: string
}

@Entity({ name: 'mon_frontend_config' })
export class MonFrontendConfig extends BaseEntity {
  @PrimaryColumn({ type: 'tinyint', unsigned: true }) id: number
  @Column({ type: 'json' }) config: FrontendConfig
}

@Entity({ name: 'mon_frontend_alert' })
@Index('idx_frontend_alert_updated', ['updatedAt', 'id'])
@Index('idx_frontend_alert_state_updated', ['state', 'updatedAt', 'id'])
export class MonFrontendAlert {
  @PrimaryColumn({ type: 'varchar', length: 32 }) id: string
  @Column({ type: 'varchar', length: 16 }) state: string
  @Column({ type: 'json' }) payload: AlertRow
  @Column({ name: 'updated_at', type: 'datetime' }) updatedAt: Date
}

// ========== MonJob ==========

@Entity({ name: 'sys_job' })
export class MonJob extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'job_id', comment: '任务ID' }) @Type() @IsNumber() jobId: number
  @Column({ name: 'job_name', comment: '任务名称', default: '', length: 64 }) @IsString() @Excel({ name: '任务名称' }) jobName: string
  @Column({ name: 'job_group', comment: '任务组名', default: 'DEFAULT', length: 64 }) @IsString() @Excel({ name: '任务组名', dictType: 'sys_job_group' }) jobGroup: string
  @Column({ name: 'invoke_target', comment: '调用目标字符串', default: null, length: 225 }) @IsString() @Excel({ name: '调用目标字符串' }) invokeTarget: string
  @Column({ name: 'cron_expression', comment: 'cron执行表达式', default: '', length: 225 }) @Excel({ name: 'cron执行表达式' }) @IsString() cronExpression: string
  @Column({ name: 'misfire_policy', comment: '计划执行错误策略（1立即执行 2执行一次 3放弃执行）', default: '3', length: 20 }) @Type() @IsString() @Excel({ name: '计划执行错误策略', readConverterExp: { 1: '立即执行', 2: '执行一次', 3: '放弃执行' } }) misfirePolicy: string
  @Column({ name: 'concurrent', comment: '是否并发执行（0允许 1禁止）', default: '1', type: 'char', length: 1 }) @Type() @IsString() concurrent: string
  @Column({ name: 'status', comment: '状态（0正常 1暂停）', default: '0', type: 'char', length: 1 }) @IsString() @Excel({ name: '状态', dictType: 'sys_job_status' }) status: string
  // 租户范围（0系统级忽略租户 1按租户遍历执行），等价芋道 @TenantJob
  @Column({ name: 'tenant_scope', comment: '租户范围（0系统级忽略租户 1按租户遍历）', default: '0', type: 'char', length: 1 }) @IsOptional() @IsString() tenantScope: string
}

// ========== MonJobLog ==========

@Entity({ name: 'mon_job_log' })
export class MonJobLog {
  @PrimaryGeneratedColumn({ name: 'job_log_id', comment: '任务日志ID' }) @Type() @IsNumber() jobLogId: number
  @Column({ name: 'job_name', comment: '任务名称', length: 64 }) @IsString() @Excel({ name: '任务名称' }) jobName: string
  @Column({ name: 'job_group', comment: '任务组名', length: 64 }) @IsString() @Excel({ name: '任务组名', dictType: 'sys_job_group' }) jobGroup: string
  @Column({ name: 'invoke_target', comment: '调用目标字符串', length: 500 }) @IsString() @Excel({ name: '调用目标字符串' }) invokeTarget: string
  @Column({ name: 'job_message', comment: '日志信息', length: 500, default: null }) @IsString() @Excel({ name: '日志信息' }) jobMessage: string
  @Column({ name: 'status', comment: '执行状态（0正常 1失败）', default: '0', type: 'char', length: 1 }) @IsString() @Excel({ name: '执行状态', dictType: 'sys_common_status' }) status: string
  @Column({ name: 'exception_info', comment: '异常信息', length: 2000, default: '' }) @IsString() @Excel({ name: '异常信息' }) exceptionInfo: string
  @CreateDateColumn({ name: 'create_time', comment: '创建时间' }) @Excel({ name: '创建时间', dateFormat: 'yyyy-MM-dd HH:mm:ss' }) createTime: Date | string
}

// ========== MonLogininfor ==========

@Entity({ name: 'mon_logininfor' })
export class MonLogininfor {
  @PrimaryGeneratedColumn({ name: 'info_id', comment: '访问ID' }) infoId: number
  @Column({ name: 'user_name', comment: '用户账号', length: 50, default: '' }) @Excel({ name: '用户账号' }) userName: string
  @Column({ name: 'ipaddr', comment: '登录IP地址', length: 128, default: '' }) @Excel({ name: '登录IP地址' }) ipaddr: string
  @Column({ name: 'login_location', comment: '登录地点', length: 255, default: '' }) @Excel({ name: '登录地点' }) loginLocation: string
  @Column({ name: 'browser', comment: '浏览器类型', length: 50, default: '' }) @Excel({ name: '浏览器类型' }) browser: string
  @Column({ name: 'os', comment: '浏览器操作系统类型', length: 50, default: '' }) @Excel({ name: '浏览器操作系统类型' }) os: string
  @Column({ name: 'status', comment: '登录状态（0成功 1失败）', length: 1, type: 'char', default: '0' }) @Excel({ name: '登录状态', dictType: 'sys_common_status' }) status: string
  @Column({ name: 'msg', comment: '提示消息', length: 255, default: '' }) @Excel({ name: '登录状态' }) msg: string
  @Column({ name: 'login_time', comment: '访问时间', type: 'datetime' }) @Excel({ name: '操作时间', dateFormat: 'yyyy-MM-dd HH:mm:ss' }) loginTime: string
  @Column({ name: 'risk_score', type: 'tinyint', unsigned: true, default: 0, comment: '风险评分' }) riskScore: number
  @Column({ name: 'risk_detail', length: 255, default: '', comment: '风险详情' }) riskDetail: string
}

// ========== MonOperLog ==========

@Entity({ name: 'mon_oper_log' })
export class MonOperLog {
  @PrimaryGeneratedColumn({ name: 'oper_id', comment: '日志主键' }) operId: number
  @Column({ name: 'title', comment: '模块标题', length: 50, default: '' }) @Excel({ name: '模块标题' }) title: string
  @Column({ name: 'business_type', comment: '业务类型', default: '0', type: 'char', length: 1 }) @Excel({ name: '业务类型', dictType: 'sys_oper_type' }) businessType: string
  @Column({ name: 'method', comment: '方法名称', length: 100, default: '' }) @Excel({ name: '方法名称' }) method: string
  @Column({ name: 'request_method', comment: '请求方式', length: 10, default: '' }) @Excel({ name: '请求方式' }) requestMethod: string
  @Column({ name: 'operator_type', comment: '操作类别（0其它 1后台用户 2手机端用户）', default: '0', type: 'char', length: 1 }) operatorType: string
  @Column({ name: 'oper_name', comment: '操作人员', length: 50, default: '' }) @Excel({ name: '操作人员' }) operName: string
  @Column({ name: 'dept_name', comment: '部门名称', length: 50, default: '' }) deptName: string
  @Column({ name: 'oper_url', comment: '请求URL', length: 255, default: '' }) @Excel({ name: '请求URL' }) operUrl: string
  @Column({ name: 'oper_ip', comment: '主机地址', length: 128, default: '' }) @Excel({ name: '主机地址' }) operIp: string
  @Column({ name: 'oper_location', comment: '操作地点', length: 255, default: '' }) @Excel({ name: '操作地点' }) operLocation: string
  @Column({ name: 'oper_param', comment: '请求参数', length: 2000, default: '' }) operParam: string
  @Column({ name: 'json_result', comment: '返回参数', length: 2000, default: '' }) jsonResult: string
  @Column({ name: 'status', comment: '操作状态（0正常 1异常）', default: 0, type: 'int' }) @Excel({ name: '操作状态', dictType: 'sys_common_status' }) status: number
  @Column({ name: 'errorMsg', comment: '返回参数', length: 2000, default: '' }) errorMsg: string
  @Column({ name: 'oper_time', comment: '操作时间', type: 'datetime' }) @Excel({ name: '操作时间', dateFormat: 'yyyy-MM-dd HH:mm:ss' }) operTime: string
}

// ========== MonTableSizeSnapshot ==========

// 表大小快照（资源监控，类日志表不继承 BaseEntity）
@Entity('sys_table_size_snapshot')
@Index('idx_snapshot_at', ['snapshotAt'])
@Index('idx_table_name', ['tableName'])
export class MonTableSizeSnapshot {
  @PrimaryGeneratedColumn({ comment: 'ID' }) id: number
  @Column({ name: 'snapshot_at', type: 'datetime', comment: '快照时间' }) snapshotAt: Date
  @Column({ name: 'table_name', length: 128, comment: '表名' }) tableName: string
  @Column({ name: 'table_rows', type: 'bigint', default: 0, comment: '行数' }) tableRows: string
  @Column({ name: 'data_size_mb', type: 'decimal', precision: 12, scale: 2, default: 0, comment: '数据大小 MB' }) dataSizeMb: string
  @Column({ name: 'index_size_mb', type: 'decimal', precision: 12, scale: 2, default: 0, comment: '索引大小 MB' }) indexSizeMb: string
}
