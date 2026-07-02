package model

import "server_go/pkg/types"

// GenTable 代码生成业务表 gen_table，对齐 NestJS GenTable
type GenTable struct {
	TableID        int    `gorm:"column:table_id;primaryKey;autoIncrement" json:"tableId"`
	TblName        string `gorm:"column:table_name;size:200;default:''" json:"tableName"`
	TableComment   string `gorm:"column:table_comment;size:500;default:''" json:"tableComment"`
	ClassName      string `gorm:"column:class_name;size:100;default:''" json:"className"`
	TplCategory    string `gorm:"column:tpl_category;size:200;default:crud" json:"tplCategory"`
	PackageName    string `gorm:"column:package_name;size:200;default:''" json:"packageName"`
	ModuleName     string `gorm:"column:module_name;size:30;default:''" json:"moduleName"`
	BusinessName   string `gorm:"column:business_name;size:30;default:''" json:"businessName"`
	FunctionName   string `gorm:"column:function_name;size:50;default:''" json:"functionName"`
	FunctionAuthor string `gorm:"column:function_author;size:50;default:''" json:"functionAuthor"`
	GenType        string `gorm:"column:gen_type;size:1;default:0" json:"genType"`
	GenPath        string `gorm:"column:gen_path;size:200;default:/" json:"genPath"`
	ParentMenuID   *int   `gorm:"column:parent_menu_id" json:"parentMenuId"`
	TreeCode       string `gorm:"column:tree_code;size:100;default:''" json:"treeCode"`
	TreeParentCode string `gorm:"column:tree_parent_code;size:100;default:''" json:"treeParentCode"`
	TreeName       string `gorm:"column:tree_name;size:100;default:''" json:"treeName"`
	SubTableName   string `gorm:"column:sub_table_name;size:64;default:''" json:"subTableName"`
	SubTableFkName string `gorm:"column:sub_table_fk_name;size:64;default:''" json:"subTableFkName"`
	types.SysBaseEntity
	Columns []GenTableColumn `gorm:"-" json:"columns,omitempty"`
}

func (GenTable) TableName() string { return "gen_table" }

// GenTableColumn 代码生成字段表 gen_table_column，对齐 NestJS GenTableColumn
type GenTableColumn struct {
	ColumnID      int    `gorm:"column:column_id;primaryKey;autoIncrement" json:"columnId"`
	TableID       int    `gorm:"column:table_id;default:0" json:"tableId"`
	ColumnName    string `gorm:"column:column_name;size:200;default:''" json:"columnName"`
	ColumnComment string `gorm:"column:column_comment;size:500;default:''" json:"columnComment"`
	ColumnType    string `gorm:"column:column_type;size:100;default:''" json:"columnType"`
	JavaType      string `gorm:"column:java_type;size:100;default:String" json:"javaType"`
	JavaField     string `gorm:"column:java_field;size:200;default:''" json:"javaField"`
	IsPk          string `gorm:"column:is_pk;size:1;default:0" json:"isPk"`
	IsIncrement   string `gorm:"column:is_increment;size:1;default:0" json:"isIncrement"`
	IsRequired    string `gorm:"column:is_required;size:1;default:0" json:"isRequired"`
	IsInsert      string `gorm:"column:is_insert;size:1;default:0" json:"isInsert"`
	IsEdit        string `gorm:"column:is_edit;size:1;default:0" json:"isEdit"`
	IsList        string `gorm:"column:is_list;size:1;default:0" json:"isList"`
	IsQuery       string `gorm:"column:is_query;size:1;default:0" json:"isQuery"`
	QueryType     string `gorm:"column:query_type;size:200;default:EQ" json:"queryType"`
	HtmlType      string `gorm:"column:html_type;size:200;default:input" json:"htmlType"`
	DictType      string `gorm:"column:dict_type;size:200;default:''" json:"dictType"`
	Sort          int    `gorm:"column:sort;default:0" json:"sort"`
	types.SysBaseEntity
}

func (GenTableColumn) TableName() string { return "gen_table_column" }
