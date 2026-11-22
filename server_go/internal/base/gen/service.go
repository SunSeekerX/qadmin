package gen

import (
	"archive/zip"
	"bytes"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"time"

	"gorm.io/gorm"

	"server_go/config"
	"server_go/internal/base/gen/model"
	"server_go/pkg/types"
)

// GenService 代码生成服务，对齐 NestJS GenService
// introspect DB（information_schema）→ gen_table/gen_table_column 配置 → 模板渲染 → 沙箱写盘
type GenService struct{ DB *gorm.DB }

func NewGenService(db *gorm.DB) *GenService { return &GenService{DB: db} }

// BatchGenCode 仅在内存打包，不调用写磁盘入口；目录来自已校验的模板路径。
func (s *GenService) BatchGenCode(names []string) ([]byte, error) {
	if len(names) == 0 {
		return nil, errors.New("请选择要生成的表")
	}
	var tables []model.GenTable
	if err := s.DB.Where("table_name IN ?", names).Order("table_name").Find(&tables).Error; err != nil {
		return nil, err
	}
	byName := make(map[string]model.GenTable, len(tables))
	ids := make([]int, 0, len(tables))
	for _, table := range tables {
		byName[table.TblName] = table
		ids = append(ids, table.TableID)
	}
	for _, name := range names {
		if _, ok := byName[name]; !ok {
			return nil, fmt.Errorf("未导入表 %s，请先导入", name)
		}
	}
	var columns []model.GenTableColumn
	if err := s.DB.Where("table_id IN ?", ids).Order("table_id, sort").Find(&columns).Error; err != nil {
		return nil, err
	}
	grouped := make(map[int][]model.GenTableColumn)
	for _, col := range columns {
		grouped[col.TableID] = append(grouped[col.TableID], col)
	}
	var buf bytes.Buffer
	w := zip.NewWriter(&buf)
	seen := make(map[string]bool)
	for _, table := range tables {
		files := RenderAll(table, grouped[table.TableID])
		paths := make([]string, 0, len(files))
		for name := range files {
			paths = append(paths, name)
		}
		sort.Strings(paths)
		for _, name := range paths {
			content := files[name]
			name = filepath.ToSlash(name)
			if !filepath.IsLocal(name) || strings.Contains(name, "\\") {
				return nil, fmt.Errorf("非法模板路径 %s", name)
			}
			if seen[name] {
				return nil, fmt.Errorf("生成文件路径冲突: %s", name)
			}
			seen[name] = true
			file, err := w.Create(name)
			if err != nil {
				return nil, err
			}
			if _, err := file.Write([]byte(content)); err != nil {
				return nil, err
			}
		}
	}
	if err := w.Close(); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}

func (s *GenService) dbName() string { return config.C.DB.Database }

// List 已导入的生成表分页
func (s *GenService) List(tableName, tableComment string, skip, take int) ([]model.GenTable, int64, error) {
	var rows []model.GenTable
	var total int64
	q := s.DB.Model(&model.GenTable{})
	if tableName != "" {
		q = q.Where("table_name LIKE ?", "%"+tableName+"%")
	}
	if tableComment != "" {
		q = q.Where("table_comment LIKE ?", "%"+tableComment+"%")
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("table_id DESC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

// DbTableRow information_schema 待导入表行
type DbTableRow struct {
	TableName    string     `json:"tableName"`
	TableComment string     `json:"tableComment"`
	CreateTime   *time.Time `json:"createTime"`
}

// ListDbTables 数据库中尚未导入的表（读 information_schema，手动分页）
func (s *GenService) ListDbTables(tableName, tableComment string, skip, take int) ([]DbTableRow, int64, error) {
	sql := `SELECT table_name AS table_name, table_comment AS table_comment, create_time AS create_time ` +
		`FROM information_schema.tables ` +
		`WHERE table_schema = ? AND table_name NOT IN ('gen_table', 'gen_table_column') ` +
		`AND table_name NOT IN (SELECT table_name FROM gen_table)`
	args := []any{s.dbName()}
	if tableName != "" {
		sql += " AND table_name LIKE ?"
		args = append(args, "%"+tableName+"%")
	}
	if tableComment != "" {
		sql += " AND table_comment LIKE ?"
		args = append(args, "%"+tableComment+"%")
	}
	sql += " ORDER BY create_time DESC"
	var all []DbTableRow
	if err := s.DB.Raw(sql, args...).Scan(&all).Error; err != nil {
		return nil, 0, err
	}
	total := int64(len(all))
	end := skip + take
	if skip > len(all) {
		skip = len(all)
	}
	if end > len(all) {
		end = len(all)
	}
	return all[skip:end], total, nil
}

// GetInfo 表 + 字段详情
func (s *GenService) GetInfo(tableID int) (*model.GenTable, error) {
	var table model.GenTable
	if err := s.DB.Where("table_id = ?", tableID).First(&table).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, errors.New("生成配置不存在")
		}
		return nil, err
	}
	var cols []model.GenTableColumn
	if err := s.DB.Where("table_id = ?", tableID).Order("sort ASC").Find(&cols).Error; err != nil {
		return nil, err
	}
	table.Columns = cols
	return &table, nil
}

// dbColumn information_schema 列结构
type dbColumn struct {
	ColumnName    string `gorm:"column:column_name"`
	ColumnComment string `gorm:"column:column_comment"`
	ColumnType    string `gorm:"column:column_type"`
	IsNullable    string `gorm:"column:is_nullable"`
	ColumnKey     string `gorm:"column:column_key"`
	Extra         string `gorm:"column:extra"`
}

func (s *GenService) readDbColumns(tableName string) ([]dbColumn, error) {
	var cols []dbColumn
	sql := `SELECT column_name AS column_name, column_comment AS column_comment, column_type AS column_type, ` +
		`is_nullable AS is_nullable, column_key AS column_key, extra AS extra ` +
		`FROM information_schema.columns WHERE table_schema = ? AND table_name = ? ORDER BY ordinal_position`
	err := s.DB.Raw(sql, s.dbName(), tableName).Scan(&cols).Error
	return cols, err
}

// buildColumn DB 列 → GenTableColumn（含默认勾选/类型推断）
func (s *GenService) buildColumn(tableID int, col dbColumn, sort int) model.GenTableColumn {
	javaType := mysqlToJavaType(col.ColumnType)
	isPk := "0"
	if col.ColumnKey == "PRI" {
		isPk = "1"
	}
	isBase := IsBaseColumn(col.ColumnName)
	isIncrement := "0"
	if strings.Contains(strings.ToLower(col.Extra), "auto_increment") {
		isIncrement = "1"
	}
	isRequired := "0"
	if col.IsNullable == "NO" && isPk != "1" && !isBase {
		isRequired = "1"
	}
	isInsert := "1"
	if isPk == "1" {
		isInsert = "0"
	}
	isEdit := "1"
	if isPk == "1" || isBase {
		isEdit = "0"
	}
	isList := "1"
	if isBase {
		isList = "0"
	}
	now := time.Now().UTC()
	c := model.GenTableColumn{
		TableID:       tableID,
		ColumnName:    col.ColumnName,
		ColumnComment: col.ColumnComment,
		ColumnType:    col.ColumnType,
		JavaType:      javaType,
		JavaField:     toCamelCase(col.ColumnName),
		IsPk:          isPk,
		IsIncrement:   isIncrement,
		IsRequired:    isRequired,
		IsInsert:      isInsert,
		IsEdit:        isEdit,
		IsList:        isList,
		IsQuery:       "0",
		QueryType:     "EQ",
		HtmlType:      inferHtmlType(col.ColumnName, javaType, isTextType(col.ColumnType)),
		DictType:      "",
		Sort:          sort,
	}
	c.CreateTime = types.FlexTime{Time: now}
	c.UpdateTime = types.FlexTime{Time: now}
	return c
}

// ImportTables 导入表（从 DB 读结构，建 gen_table + gen_table_column）
func (s *GenService) ImportTables(tableNames []string) error {
	for _, tableName := range tableNames {
		if tableName == "" {
			continue
		}
		var exist model.GenTable
		err := s.DB.Where("table_name = ?", tableName).First(&exist).Error
		if err == nil {
			continue // 已存在
		}
		if !errors.Is(err, gorm.ErrRecordNotFound) {
			return err
		}
		var meta struct {
			TableComment string `gorm:"column:table_comment"`
		}
		s.DB.Raw("SELECT table_comment AS table_comment FROM information_schema.tables WHERE table_schema = ? AND table_name = ?",
			s.dbName(), tableName).Scan(&meta)
		businessName := toCamelCase(stripTablePrefix(tableName))
		now := time.Now().UTC()
		fn := meta.TableComment
		if fn == "" {
			fn = businessName
		}
		table := model.GenTable{
			TblName:      tableName,
			TableComment: meta.TableComment,
			ClassName:    toPascalCase(stripTablePrefix(tableName)),
			BusinessName: businessName,
			ModuleName:   "system",
			FunctionName: fn,
			TplCategory:  "crud",
			GenType:      "0",
			GenPath:      "/",
		}
		table.CreateTime = types.FlexTime{Time: now}
		table.UpdateTime = types.FlexTime{Time: now}
		if err := s.DB.Create(&table).Error; err != nil {
			return err
		}
		dbCols, err := s.readDbColumns(tableName)
		if err != nil {
			return err
		}
		cols := make([]model.GenTableColumn, 0, len(dbCols))
		for i, dc := range dbCols {
			cols = append(cols, s.buildColumn(table.TableID, dc, i+1))
		}
		if len(cols) > 0 {
			if err := s.DB.Create(&cols).Error; err != nil {
				return err
			}
		}
	}
	return nil
}

// Update 修改生成配置（表字段 + 各列配置）
func (s *GenService) Update(table *model.GenTable, columns []model.GenTableColumn) error {
	var exist model.GenTable
	if err := s.DB.Where("table_id = ?", table.TableID).First(&exist).Error; err != nil {
		return nil // 不存在则 no-op
	}
	fields := map[string]any{
		"table_comment": table.TableComment, "class_name": table.ClassName,
		"function_name": table.FunctionName, "function_author": table.FunctionAuthor,
		"remark": table.Remark, "gen_type": table.GenType, "gen_path": table.GenPath,
		"module_name": table.ModuleName, "business_name": table.BusinessName,
		"package_name": table.PackageName, "parent_menu_id": table.ParentMenuID,
		"tpl_category": table.TplCategory, "tree_code": table.TreeCode,
		"tree_name": table.TreeName, "tree_parent_code": table.TreeParentCode,
		"sub_table_name": table.SubTableName, "sub_table_fk_name": table.SubTableFkName,
		"update_time": time.Now().UTC(),
	}
	if err := s.DB.Model(&model.GenTable{}).Where("table_id = ?", table.TableID).Updates(fields).Error; err != nil {
		return err
	}
	for _, col := range columns {
		if col.ColumnID == 0 {
			continue
		}
		cf := map[string]any{
			"column_comment": col.ColumnComment, "java_type": col.JavaType, "java_field": col.JavaField,
			"is_insert": col.IsInsert, "is_edit": col.IsEdit, "is_list": col.IsList,
			"is_query": col.IsQuery, "is_required": col.IsRequired, "query_type": col.QueryType,
			"html_type": col.HtmlType, "dict_type": col.DictType, "sort": col.Sort,
			"update_time": time.Now().UTC(),
		}
		if err := s.DB.Model(&model.GenTableColumn{}).Where("column_id = ?", col.ColumnID).Updates(cf).Error; err != nil {
			return err
		}
	}
	return nil
}

// Delete 删除生成配置（表 + 字段）
func (s *GenService) Delete(tableIDs []int) error {
	if err := s.DB.Where("table_id IN ?", tableIDs).Delete(&model.GenTable{}).Error; err != nil {
		return err
	}
	return s.DB.Where("table_id IN ?", tableIDs).Delete(&model.GenTableColumn{}).Error
}

// Preview 返回 { 相对路径: 源码 }
func (s *GenService) Preview(tableID int) (map[string]string, error) {
	table, err := s.GetInfo(tableID)
	if err != nil {
		return nil, err
	}
	return RenderAll(*table, table.Columns), nil
}

// GenCode 生成到磁盘（沙箱 codegen-output 内）
func (s *GenService) GenCode(tableName string) (string, error) {
	var table model.GenTable
	if err := s.DB.Where("table_name = ?", tableName).First(&table).Error; err != nil {
		return "", errors.New("未导入该表，请先导入")
	}
	var cols []model.GenTableColumn
	if err := s.DB.Where("table_id = ?", table.TableID).Order("sort ASC").Find(&cols).Error; err != nil {
		return "", err
	}
	table.Columns = cols
	files := RenderAll(table, cols)
	outDir, err := s.resolveOutDir(&table)
	if err != nil {
		return "", err
	}
	for rel, content := range files {
		full := filepath.Join(outDir, rel)
		if err := os.MkdirAll(filepath.Dir(full), 0o755); err != nil {
			return "", err
		}
		if err := os.WriteFile(full, []byte(content), 0o644); err != nil {
			return "", err
		}
	}
	return outDir, nil
}

// resolveOutDir 输出目录限定在沙箱根（codegen-output）内，防路径逃逸（对齐 NestJS resolveOutDir）
func (s *GenService) resolveOutDir(table *model.GenTable) (string, error) {
	cwd, _ := os.Getwd()
	sandboxRoot, _ := filepath.Abs(filepath.Join(cwd, "codegen-output"))
	sub := table.BusinessName
	if sub == "" {
		sub = "gen"
	}
	if table.GenType == "1" && table.GenPath != "" && table.GenPath != "/" {
		sub = strings.TrimLeft(table.GenPath, "/\\")
	}
	outDir, _ := filepath.Abs(filepath.Join(sandboxRoot, sub))
	if outDir != sandboxRoot && !strings.HasPrefix(outDir, sandboxRoot+string(filepath.Separator)) {
		return "", errors.New("生成路径越界，必须位于 codegen-output 沙箱目录内")
	}
	return outDir, nil
}

// SynchDb 同步数据库：新增列补入，删除列移除，已有列配置保留
func (s *GenService) SynchDb(tableName string) error {
	var table model.GenTable
	if err := s.DB.Where("table_name = ?", tableName).First(&table).Error; err != nil {
		return errors.New("未导入该表")
	}
	dbCols, err := s.readDbColumns(tableName)
	if err != nil {
		return err
	}
	var existing []model.GenTableColumn
	if err := s.DB.Where("table_id = ?", table.TableID).Find(&existing).Error; err != nil {
		return err
	}
	existingNames := map[string]bool{}
	for _, c := range existing {
		existingNames[c.ColumnName] = true
	}
	dbNames := map[string]bool{}
	var toAdd []model.GenTableColumn
	for i, dc := range dbCols {
		dbNames[dc.ColumnName] = true
		if !existingNames[dc.ColumnName] {
			toAdd = append(toAdd, s.buildColumn(table.TableID, dc, len(existing)+i+1))
		}
	}
	if len(toAdd) > 0 {
		if err := s.DB.Create(&toAdd).Error; err != nil {
			return err
		}
	}
	var removeIDs []int
	for _, c := range existing {
		if !dbNames[c.ColumnName] {
			removeIDs = append(removeIDs, c.ColumnID)
		}
	}
	if len(removeIDs) > 0 {
		return s.DB.Where("column_id IN ?", removeIDs).Delete(&model.GenTableColumn{}).Error
	}
	return nil
}
