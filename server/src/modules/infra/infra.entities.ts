// infra 模块实体聚合，DTO 见 infra.dto.ts
// [人工决策-2026-06-20 12:37:04] 见 system.entities.ts 同批次说明

import { Type } from 'class-transformer'
import { IsIn, IsNumber, IsObject, IsOptional, IsString } from 'class-validator'
import { Column, Entity, Index, PrimaryGeneratedColumn } from 'typeorm'

import { BaseEntity } from 'src/common/base_entity'
import { StorageConfig } from 'src/shared/file_storage'

// ========== InfraApiAccessLog ==========

// API 访问日志（日志表，按约定不继承 BaseEntity）
@Entity({ name: 'api_access_log' })
@Index('idx_create_time', ['createTime'])
export class InfraApiAccessLog {
  @PrimaryGeneratedColumn({ name: 'id', comment: '日志编号' }) id: number
  @Column({ name: 'user_id', comment: '用户编号', default: 0 }) userId: number
  @Column({ name: 'request_method', comment: '请求方法', length: 16, default: '' }) requestMethod: string
  @Column({ name: 'request_url', comment: '请求地址', length: 255, default: '' }) requestUrl: string
  @Column({ name: 'request_params', comment: '请求参数', type: 'text', nullable: true }) requestParams: string
  @Column({ name: 'user_ip', comment: '用户 IP', length: 50, default: '' }) userIp: string
  @Column({ name: 'user_agent', comment: '浏览器 UA', length: 512, default: '' }) userAgent: string
  @Column({ name: 'status', comment: 'HTTP 状态码', default: 0 }) status: number
  @Column({ name: 'result_code', comment: '业务结果码', default: 0 }) resultCode: number
  @Column({ name: 'result_msg', comment: '业务结果信息', length: 512, default: '' }) resultMsg: string
  @Column({ name: 'duration', comment: '耗时(ms)', default: 0 }) duration: number
  @Column({ name: 'create_time', comment: '创建时间', type: 'datetime' }) createTime: Date | string
}

// ========== InfraApiErrorLog ==========

// API 错误日志（日志表，按约定不继承 BaseEntity），记录未捕获/服务端异常的堆栈
@Entity({ name: 'api_error_log' })
export class InfraApiErrorLog {
  @PrimaryGeneratedColumn({ name: 'id', comment: '日志编号' }) id: number
  @Column({ name: 'user_id', comment: '用户编号', default: 0 }) userId: number
  @Column({ name: 'request_method', comment: '请求方法', length: 16, default: '' }) requestMethod: string
  @Column({ name: 'request_url', comment: '请求地址', length: 255, default: '' }) requestUrl: string
  @Column({ name: 'request_params', comment: '请求参数', type: 'text', nullable: true }) requestParams: string
  @Column({ name: 'user_ip', comment: '用户 IP', length: 50, default: '' }) userIp: string
  @Column({ name: 'user_agent', comment: '浏览器 UA', length: 512, default: '' }) userAgent: string
  @Column({ name: 'exception_name', comment: '异常类名', length: 255, default: '' }) exceptionName: string
  @Column({ name: 'exception_message', comment: '异常消息', type: 'text', nullable: true }) exceptionMessage: string
  @Column({ name: 'exception_stack_trace', comment: '异常堆栈', type: 'longtext', nullable: true }) exceptionStackTrace: string
  @Column({ name: 'process_status', comment: '处理状态（0未处理 1已处理 2已忽略）', length: 1, type: 'char', default: '0' }) processStatus: string
  @Column({ name: 'create_time', comment: '创建时间', type: 'datetime' }) createTime: Date
}

// ========== InfraFileConfig ==========

// 文件存储配置，等价芋道 infra_file_config（全局共享，超管管理）
@Entity({ name: 'file_config' })
export class InfraFileConfig extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '配置编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'name', comment: '配置名', length: 64 }) @IsString() name: string
  /* 存储类型（local 本地 / s3 S3兼容 / ftp / sftp） */
  @Column({ name: 'storage', comment: '存储类型（local/s3/ftp/sftp）', length: 16, default: 'local' }) @IsString() @IsIn(['local', 's3', 'ftp', 'sftp']) storage: string
  /* 存储参数（local: basePath/domain；s3: endpoint/region/bucket/accessKey/secretKey/domain；ftp/sftp: host/port/username/password/basePath/domain） */
  @Column({ name: 'config', comment: '存储参数 JSON', type: 'json' }) @IsObject() config: StorageConfig
  @Column({ name: 'master', comment: '是否主配置（0否 1是）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() master: string
}

// ========== InfraFileRecord ==========

// 文件记录，等价芋道 infra_file（表名 file），程序关联 config_id
@Entity({ name: 'file' })
export class InfraFileRecord extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'id', comment: '文件编号' }) @Type() @IsNumber() id: number
  @Column({ name: 'config_id', comment: '存储配置编号', default: 0 }) configId: number
  @Column({ name: 'name', comment: '原始文件名', length: 255, default: '' }) @IsString() name: string
  /* 存储路径（key） */
  @Column({ name: 'path', comment: '存储路径', length: 512, default: '' }) @IsString() path: string
  @Column({ name: 'url', comment: '访问地址', length: 1024, default: '' }) @IsString() url: string
  /* 文件类型（MIME） */
  @Column({ name: 'type', comment: '文件类型', length: 128, default: '' }) @IsString() type: string
  /* 文件大小（字节） */
  @Column({ name: 'size', comment: '文件大小', default: 0 }) size: number
}
