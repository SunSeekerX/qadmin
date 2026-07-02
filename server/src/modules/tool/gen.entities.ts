import { Type } from 'class-transformer'
import { IsNumber, IsOptional, IsString } from 'class-validator'
import { Column, Entity, PrimaryGeneratedColumn } from 'typeorm'

import { BaseEntity } from 'src/common/base_entity'

// 代码生成业务表，等价 RuoYi gen_table
@Entity({ name: 'gen_table' })
export class GenTable extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'table_id', comment: '编号' }) @Type() @IsNumber() tableId: number
  @Column({ name: 'table_name', comment: '表名称', length: 200, default: '' }) @IsString() tableName: string
  @Column({ name: 'table_comment', comment: '表描述', length: 500, default: '' }) @IsOptional() @IsString() tableComment: string
  @Column({ name: 'class_name', comment: '实体类名称', length: 100, default: '' }) @IsOptional() @IsString() className: string
  @Column({ name: 'tpl_category', comment: '模板类型（crud 单表 / tree 树表）', length: 200, default: 'crud' }) @IsOptional() @IsString() tplCategory: string
  @Column({ name: 'package_name', comment: '生成包路径', length: 200, default: '' }) @IsOptional() @IsString() packageName: string
  @Column({ name: 'module_name', comment: '模块名（如 system / biz）', length: 30, default: '' }) @IsOptional() @IsString() moduleName: string
  @Column({ name: 'business_name', comment: '业务名（如 user）', length: 30, default: '' }) @IsOptional() @IsString() businessName: string
  @Column({ name: 'function_name', comment: '功能名（如 用户）', length: 50, default: '' }) @IsOptional() @IsString() functionName: string
  @Column({ name: 'function_author', comment: '作者', length: 50, default: '' }) @IsOptional() @IsString() functionAuthor: string
  @Column({ name: 'gen_type', comment: '生成方式（0 zip 下载 / 1 写入自定义路径）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() genType: string
  @Column({ name: 'gen_path', comment: '生成路径（gen_type=1 时使用）', length: 200, default: '/' }) @IsOptional() @IsString() genPath: string
  @Column({ name: 'parent_menu_id', comment: '上级菜单ID', nullable: true }) @IsOptional() @Type() @IsNumber() parentMenuId?: number
  @Column({ name: 'tree_code', comment: '树编码字段', length: 100, default: '' }) @IsOptional() @IsString() treeCode: string
  @Column({ name: 'tree_parent_code', comment: '树父编码字段', length: 100, default: '' }) @IsOptional() @IsString() treeParentCode: string
  @Column({ name: 'tree_name', comment: '树名称字段', length: 100, default: '' }) @IsOptional() @IsString() treeName: string
  @Column({ name: 'sub_table_name', comment: '子表名', length: 64, default: '' }) @IsOptional() @IsString() subTableName: string
  @Column({ name: 'sub_table_fk_name', comment: '子表外键名', length: 64, default: '' }) @IsOptional() @IsString() subTableFkName: string
  // 非持久化：getInfo 时挂载字段列表，供前端编辑/生成
  columns?: GenTableColumn[]
}

// 代码生成字段表，等价 RuoYi gen_table_column；字段名与前端 editTable.vue 绑定保持一致
@Entity({ name: 'gen_table_column' })
export class GenTableColumn extends BaseEntity {
  @PrimaryGeneratedColumn({ name: 'column_id', comment: '编号' }) @Type() @IsNumber() columnId: number
  @Column({ name: 'table_id', comment: '归属表编号', default: 0 }) @Type() @IsNumber() tableId: number
  @Column({ name: 'column_name', comment: '列名', length: 200, default: '' }) @IsString() columnName: string
  @Column({ name: 'column_comment', comment: '列描述', length: 500, default: '' }) @IsOptional() @IsString() columnComment: string
  @Column({ name: 'column_type', comment: '列物理类型', length: 100, default: '' }) @IsOptional() @IsString() columnType: string
  // 保留 RuoYi 字段名 javaType（前端下拉值：Long/String/Integer/Double/BigDecimal/Date/Boolean），生成时映射为 TS 类型
  @Column({ name: 'java_type', comment: '类型（Long/String/Date 等）', length: 100, default: 'String' }) @IsOptional() @IsString() javaType: string
  @Column({ name: 'java_field', comment: '属性名（camelCase）', length: 200, default: '' }) @IsOptional() @IsString() javaField: string
  @Column({ name: 'is_pk', comment: '是否主键（1是）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() isPk: string
  @Column({ name: 'is_increment', comment: '是否自增（1是）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() isIncrement: string
  @Column({ name: 'is_required', comment: '是否必填（1是）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() isRequired: string
  @Column({ name: 'is_insert', comment: '是否新增字段（1是）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() isInsert: string
  @Column({ name: 'is_edit', comment: '是否编辑字段（1是）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() isEdit: string
  @Column({ name: 'is_list', comment: '是否列表字段（1是）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() isList: string
  @Column({ name: 'is_query', comment: '是否查询字段（1是）', length: 1, type: 'char', default: '0' }) @IsOptional() @IsString() isQuery: string
  @Column({ name: 'query_type', comment: '查询方式（EQ/NE/GT/GTE/LT/LTE/LIKE/BETWEEN）', length: 200, default: 'EQ' }) @IsOptional() @IsString() queryType: string
  @Column({ name: 'html_type', comment: '显示类型（input/textarea/select/radio/checkbox/datetime/imageUpload/fileUpload）', length: 200, default: 'input' }) @IsOptional() @IsString() htmlType: string
  @Column({ name: 'dict_type', comment: '字典类型', length: 200, default: '' }) @IsOptional() @IsString() dictType: string
  @Column({ name: 'sort', comment: '排序', default: 0 }) @IsOptional() @Type() @IsNumber() sort: number
}
