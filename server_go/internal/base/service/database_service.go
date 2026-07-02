package service

import (
	"fmt"
	"regexp"
	"strconv"
	"strings"

	"gorm.io/gorm"

	"server_go/internal/base/dto"
)

// DatabaseService 数据库浏览服务
type DatabaseService struct {
	DB *gorm.DB
}

func NewDatabaseService(db *gorm.DB) *DatabaseService {
	return &DatabaseService{DB: db}
}

// 表名合法性正则：只允许字母、数字、下划线
var tableNameRegex = regexp.MustCompile(`^[a-zA-Z0-9_]+$`)

// validateTableName 验证表名是否存在（防 SQL 注入）
func (s *DatabaseService) validateTableName(tableName string) (string, error) {
	if !tableNameRegex.MatchString(tableName) {
		return "", fmt.Errorf("非法表名")
	}
	var safeName string
	err := s.DB.Raw(
		"SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?",
		tableName,
	).Scan(&safeName).Error
	if err != nil {
		return "", err
	}
	if safeName == "" {
		return "", fmt.Errorf("表不存在")
	}
	return safeName, nil
}

// ========== ListTables ==========

func (s *DatabaseService) ListTables() ([]dto.TableInfo, error) {
	type rawTableInfo struct {
		TableName     string  `gorm:"column:tableName"`
		AutoIncrement *int64  `gorm:"column:autoIncrement"`
		UpdateTime    *string `gorm:"column:updateTime"`
		DataLength    int64   `gorm:"column:dataLength"`
		IndexLength   int64   `gorm:"column:indexLength"`
		Engine        string  `gorm:"column:engine"`
		TableRows     int64   `gorm:"column:tableRows"`
		TableComment  string  `gorm:"column:tableComment"`
		CreateTime    string  `gorm:"column:createTime"`
	}
	var raw []rawTableInfo
	err := s.DB.Raw(`
		SELECT
			TABLE_NAME as tableName,
			AUTO_INCREMENT as autoIncrement,
			UPDATE_TIME as updateTime,
			DATA_LENGTH as dataLength,
			INDEX_LENGTH as indexLength,
			ENGINE as engine,
			TABLE_ROWS as tableRows,
			TABLE_COMMENT as tableComment,
			CREATE_TIME as createTime
		FROM information_schema.TABLES
		WHERE TABLE_SCHEMA = DATABASE()
		ORDER BY TABLE_NAME
	`).Scan(&raw).Error
	if err != nil {
		return nil, err
	}
	tables := make([]dto.TableInfo, len(raw))
	for i, r := range raw {
		var autoInc *string
		if r.AutoIncrement != nil {
			s := strconv.FormatInt(*r.AutoIncrement, 10)
			autoInc = &s
		}
		tables[i] = dto.TableInfo{
			TableName:     r.TableName,
			AutoIncrement: autoInc,
			UpdateTime:    r.UpdateTime,
			DataLength:    strconv.FormatInt(r.DataLength, 10),
			IndexLength:   strconv.FormatInt(r.IndexLength, 10),
			Engine:        r.Engine,
			TableRows:     r.TableRows,
			TableComment:  r.TableComment,
			CreateTime:    r.CreateTime,
		}
	}
	return tables, nil
}

// ========== GetColumns ==========

func (s *DatabaseService) GetColumns(tableName string) ([]dto.ColumnInfo, error) {
	safe, err := s.validateTableName(tableName)
	if err != nil {
		return nil, err
	}
	var columns []dto.ColumnInfo
	err = s.DB.Raw(`
		SELECT
			COLUMN_NAME as columnName,
			COLUMN_TYPE as columnType,
			IS_NULLABLE as isNullable,
			COLUMN_DEFAULT as columnDefault,
			COLUMN_COMMENT as columnComment,
			COLUMN_KEY as columnKey,
			EXTRA as extra,
			ORDINAL_POSITION as ordinalPosition
		FROM information_schema.COLUMNS
		WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?
		ORDER BY ORDINAL_POSITION`,
		safe,
	).Scan(&columns).Error
	return columns, err
}

// ========== GetIndexes ==========

func (s *DatabaseService) GetIndexes(tableName string) ([]map[string]interface{}, error) {
	safe, err := s.validateTableName(tableName)
	if err != nil {
		return nil, err
	}
	var indexes []map[string]interface{}
	err = s.DB.Raw(fmt.Sprintf("SHOW INDEX FROM `%s`", safe)).Scan(&indexes).Error
	if err != nil {
		return nil, err
	}
	// 对齐 NestJS: Cardinality 返回 string 类型
	for _, idx := range indexes {
		if v, ok := idx["Cardinality"]; ok {
			switch n := v.(type) {
			case int64:
				idx["Cardinality"] = strconv.FormatInt(n, 10)
			case float64:
				idx["Cardinality"] = strconv.FormatInt(int64(n), 10)
			case int:
				idx["Cardinality"] = strconv.Itoa(n)
			}
		}
	}
	return indexes, nil
}

// ========== GetTableData ==========

// validateColumnName 验证列名存在于表中（防 SQL 注入）
func (s *DatabaseService) validateColumnName(tableName, columnName string) (string, error) {
	if !tableNameRegex.MatchString(columnName) {
		return "", fmt.Errorf("非法列名")
	}
	var safeName string
	err := s.DB.Raw(
		"SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND COLUMN_NAME = ?",
		tableName, columnName,
	).Scan(&safeName).Error
	if err != nil {
		return "", err
	}
	if safeName == "" {
		return "", fmt.Errorf("列不存在")
	}
	return safeName, nil
}

// getPrimaryKeyColumns 获取表的主键列
func (s *DatabaseService) getPrimaryKeyColumns(tableName string) ([]string, error) {
	type pkCol struct {
		ColumnName string `gorm:"column:columnName"`
	}
	var cols []pkCol
	if err := s.DB.Raw(
		"SELECT COLUMN_NAME as columnName FROM information_schema.KEY_COLUMN_USAGE WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND CONSTRAINT_NAME = 'PRIMARY' ORDER BY ORDINAL_POSITION",
		tableName,
	).Scan(&cols).Error; err != nil {
		return nil, err
	}
	result := make([]string, 0, len(cols))
	for _, c := range cols {
		result = append(result, c.ColumnName)
	}
	return result, nil
}

func (s *DatabaseService) GetTableData(tableName string, pageNum, pageSize int) (*dto.TableDataResult, error) {
	return s.GetTableDataFiltered(tableName, dto.TableDataQuery{PageNum: pageNum, PageSize: pageSize})
}

func (s *DatabaseService) GetTableDataFiltered(tableName string, q dto.TableDataQuery) (*dto.TableDataResult, error) {
	safe, err := s.validateTableName(tableName)
	if err != nil {
		return nil, err
	}

	if q.PageNum < 1 {
		q.PageNum = 1
	}
	if q.PageSize < 1 || q.PageSize > 1000 {
		q.PageSize = 100
	}

	// WHERE
	whereClause := ""
	var whereArgs []interface{}
	if q.FilterColumn != "" && q.FilterValue != "" {
		safeCol, colErr := s.validateColumnName(safe, q.FilterColumn)
		if colErr != nil {
			return nil, colErr
		}
		if q.FilterMode == "exact" {
			whereClause = fmt.Sprintf("WHERE `%s` = ?", safeCol)
			whereArgs = append(whereArgs, q.FilterValue)
		} else {
			whereClause = fmt.Sprintf("WHERE `%s` LIKE ?", safeCol)
			whereArgs = append(whereArgs, "%"+q.FilterValue+"%")
		}
	}

	// COUNT
	var total int64
	countArgs := make([]interface{}, len(whereArgs))
	copy(countArgs, whereArgs)
	if err := s.DB.Raw(fmt.Sprintf("SELECT COUNT(*) FROM `%s` %s", safe, whereClause), countArgs...).Scan(&total).Error; err != nil {
		return nil, err
	}

	// ORDER BY
	orderClause := ""
	pkCols, err := s.getPrimaryKeyColumns(safe)
	if err != nil {
		return nil, err
	}
	if q.OrderByColumn != "" {
		safeOrderCol, orderErr := s.validateColumnName(safe, q.OrderByColumn)
		if orderErr != nil {
			return nil, orderErr
		}
		direction := "DESC"
		if q.IsAsc == "ascending" {
			direction = "ASC"
		}
		orderClause = fmt.Sprintf("ORDER BY `%s` %s", safeOrderCol, direction)
		// 追加主键列保证分页稳定
		for _, pk := range pkCols {
			if pk != safeOrderCol {
				orderClause += fmt.Sprintf(", `%s` %s", pk, direction)
			}
		}
	} else if len(pkCols) > 0 {
		parts := make([]string, 0, len(pkCols))
		for _, pk := range pkCols {
			parts = append(parts, fmt.Sprintf("`%s` ASC", pk))
		}
		orderClause = "ORDER BY " + strings.Join(parts, ", ")
	}

	// 数据查询
	offset := (q.PageNum - 1) * q.PageSize
	queryArgs := make([]interface{}, len(whereArgs))
	copy(queryArgs, whereArgs)
	queryArgs = append(queryArgs, q.PageSize, offset)
	var rows []map[string]interface{}
	err = s.DB.Raw(fmt.Sprintf("SELECT * FROM `%s` %s %s LIMIT ? OFFSET ?", safe, whereClause, orderClause), queryArgs...).Scan(&rows).Error
	if err != nil {
		return nil, err
	}

	// 列名列表
	var columns []string
	if len(rows) > 0 {
		for k := range rows[0] {
			columns = append(columns, k)
		}
	} else {
		type ColName struct {
			ColumnName string `gorm:"column:columnName"`
		}
		var colNames []ColName
		if err := s.DB.Raw(
			"SELECT COLUMN_NAME as columnName FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? ORDER BY ORDINAL_POSITION",
			safe,
		).Scan(&colNames).Error; err != nil {
			return nil, err
		}
		for _, cn := range colNames {
			columns = append(columns, cn.ColumnName)
		}
	}

	return &dto.TableDataResult{
		Rows:    rows,
		Total:   total,
		Columns: columns,
	}, nil
}

// ========== GetCreateSQL ==========

func (s *DatabaseService) GetCreateSQL(tableName string) (*dto.CreateSQLResult, error) {
	safe, err := s.validateTableName(tableName)
	if err != nil {
		return nil, err
	}

	type ShowCreateRow struct {
		Table       string `gorm:"column:Table"`
		CreateTable string `gorm:"column:Create Table"`
	}
	var row ShowCreateRow
	err = s.DB.Raw(fmt.Sprintf("SHOW CREATE TABLE `%s`", safe)).Scan(&row).Error
	if err != nil {
		return nil, err
	}

	return &dto.CreateSQLResult{
		TableName: safe,
		CreateSQL: row.CreateTable,
	}, nil
}

// ParsePageParams 解析分页参数
func ParsePageParams(pageNumStr, pageSizeStr string) (int, int) {
	pageNum, _ := strconv.Atoi(pageNumStr)
	pageSize, _ := strconv.Atoi(pageSizeStr)
	if pageNum < 1 {
		pageNum = 1
	}
	if pageSize < 1 {
		pageSize = 100
	}
	return pageNum, pageSize
}
