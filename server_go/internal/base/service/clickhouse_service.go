package service

import (
	"context"
	"database/sql"
	"fmt"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"time"
)

// ClickHouseService 与概览共用惰性连接。未配置或暂时离线只影响管理请求，不影响启动。
type ClickHouseService struct {
	DB       *sql.DB
	Database string
}

func NewClickHouseService(db *sql.DB, dsn string) *ClickHouseService {
	name := "default"
	if u, err := url.Parse(dsn); err == nil {
		if v := u.Query().Get("database"); v != "" {
			name = v
		} else if v := strings.Trim(u.Path, "/"); v != "" {
			name = v
		}
	}
	return &ClickHouseService{DB: db, Database: name}
}

// 基线保持单一来源；支持子项目及仓库根工作目录，不生成第二份 DDL。
func readSharedBaseline(kind, name string) (string, error) {
	for _, root := range []string{"../server_data/shared", "server_data/shared"} {
		b, err := os.ReadFile(filepath.Join(root, kind, name))
		if err == nil {
			return string(b), nil
		}
		if !os.IsNotExist(err) {
			return "", err
		}
	}
	return "", fmt.Errorf("%s 文件不存在", name)
}

func (s *ClickHouseService) GetDdlContent() (map[string]any, error) {
	if !tableNameRegex.MatchString(s.Database) {
		return nil, fmt.Errorf("非法 ClickHouse 库名")
	}
	content, err := readSharedBaseline("clickhouse", "clickhouse_ddl.sql")
	if err != nil {
		return nil, err
	}
	return map[string]any{"content": strings.ReplaceAll(content, "__DB__", s.Database), "database": s.Database}, nil
}

func (s *ClickHouseService) query(ctx context.Context, query string, args ...any) ([]map[string]any, error) {
	if s.DB == nil {
		return nil, fmt.Errorf("ClickHouse 未配置")
	}
	ctx, cancel := context.WithTimeout(ctx, 15*time.Second)
	defer cancel()
	rows, err := s.DB.QueryContext(ctx, query, args...)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	cols, err := rows.Columns()
	if err != nil {
		return nil, err
	}
	types, err := rows.ColumnTypes()
	if err != nil {
		return nil, err
	}
	out := make([]map[string]any, 0)
	for rows.Next() {
		values := make([]any, len(cols))
		dest := make([]any, len(cols))
		for i := range values {
			dest[i] = &values[i]
		}
		if err := rows.Scan(dest...); err != nil {
			return nil, err
		}
		row := make(map[string]any, len(cols))
		for i, col := range cols {
			value := values[i]
			switch v := value.(type) {
			case []byte:
				value = string(v)
			case time.Time:
				if types[i].DatabaseTypeName() == "Date" {
					value = v.Format("2006-01-02")
				} else {
					value = v.Format("2006-01-02 15:04:05.999999999")
				}
			}
			row[col] = value
		}
		out = append(out, row)
	}
	return out, rows.Err()
}

func (s *ClickHouseService) validateTable(ctx context.Context, name string) error {
	if !tableNameRegex.MatchString(name) {
		return fmt.Errorf("非法表名")
	}
	rows, err := s.query(ctx, "SELECT name FROM system.tables WHERE database=currentDatabase() AND name=?", name)
	if err != nil {
		return err
	}
	if len(rows) == 0 {
		return fmt.Errorf("表不存在")
	}
	return nil
}

func (s *ClickHouseService) GetTables(ctx context.Context) ([]map[string]any, error) {
	return s.query(ctx, `SELECT t.name AS tableName, t.engine AS engine,
		ifNull(t.total_rows, 0) AS totalRows, ifNull(t.total_bytes, 0) AS totalBytes,
		t.partition_key AS partitionKey, t.sorting_key AS sortingKey, t.primary_key AS primaryKey,
		t.metadata_modification_time AS metadataModificationTime,
		ifNull(p.partitionCount, 0) AS partitionCount, ifNull(p.activeRows, 0) AS activeRows,
		ifNull(p.diskBytes, 0) AS diskBytes, ifNull(p.minDate, '') AS minDate, ifNull(p.maxDate, '') AS maxDate
		FROM system.tables t LEFT JOIN (
		 SELECT table, count() AS partitionCount, sum(rows) AS activeRows, sum(bytes_on_disk) AS diskBytes,
		 toString(min(min_date)) AS minDate, toString(max(max_date)) AS maxDate
		 FROM system.parts WHERE database=currentDatabase() AND active=1 GROUP BY table
		) p ON t.name=p.table
		WHERE t.database=currentDatabase() AND t.engine NOT IN ('MaterializedView', 'View') ORDER BY t.name`)
}

func (s *ClickHouseService) GetColumns(ctx context.Context, table string) ([]map[string]any, error) {
	if err := s.validateTable(ctx, table); err != nil {
		return nil, err
	}
	return s.query(ctx, `SELECT name AS columnName, type AS columnType, default_kind AS defaultKind,
	 default_expression AS defaultExpression, comment, is_in_sorting_key AS isInSortingKey,
	 is_in_primary_key AS isInPrimaryKey, is_in_partition_key AS isInPartitionKey
	 FROM system.columns WHERE database=currentDatabase() AND table=? ORDER BY position`, table)
}

type ChDataQuery struct {
	PageNum       int    `form:"pageNum"`
	PageSize      int    `form:"pageSize"`
	OrderByColumn string `form:"orderByColumn"`
	IsAsc         string `form:"isAsc"`
	FilterColumn  string `form:"filterColumn"`
	FilterValue   string `form:"filterValue"`
	FilterMode    string `form:"filterMode"`
}

func (s *ClickHouseService) GetData(ctx context.Context, table string, q ChDataQuery) (map[string]any, error) {
	cols, err := s.GetColumns(ctx, table)
	if err != nil {
		return nil, err
	}
	names := make([]string, 0, len(cols))
	allowed := make(map[string]bool, len(cols))
	for _, col := range cols {
		name := fmt.Sprint(col["columnName"])
		names = append(names, name)
		allowed[name] = true
	}
	where := ""
	args := make([]any, 0)
	if q.FilterColumn != "" && q.FilterValue != "" {
		if !allowed[q.FilterColumn] {
			return nil, fmt.Errorf("过滤列不存在")
		}
		where = " WHERE toString(" + quoteCH(q.FilterColumn) + ") LIKE ?"
		value := "%" + q.FilterValue + "%"
		if q.FilterMode == "exact" {
			where = " WHERE toString(" + quoteCH(q.FilterColumn) + ") = ?"
			value = q.FilterValue
		}
		args = append(args, value)
	}
	order := ""
	if q.OrderByColumn != "" {
		if !allowed[q.OrderByColumn] {
			return nil, fmt.Errorf("排序列不存在")
		}
		dir := "DESC"
		if q.IsAsc == "ascending" {
			dir = "ASC"
		}
		order = " ORDER BY " + quoteCH(q.OrderByColumn) + " " + dir
	} else {
		meta, err := s.query(ctx, "SELECT sorting_key AS sortingKey FROM system.tables WHERE database=currentDatabase() AND name=?", table)
		if err != nil {
			return nil, err
		}
		if len(meta) > 0 && meta[0]["sortingKey"] != "" {
			order = " ORDER BY " + fmt.Sprint(meta[0]["sortingKey"])
		}
	}
	if q.PageNum < 1 {
		q.PageNum = 1
	}
	if q.PageSize < 1 {
		q.PageSize = 100
	}
	if q.PageSize > 1000 {
		return nil, fmt.Errorf("每页条数不能超过 1000")
	}
	if q.PageNum-1 > int(^uint(0)>>1)/q.PageSize {
		return nil, fmt.Errorf("页码超出范围")
	}
	counts, err := s.query(ctx, "SELECT count() AS total FROM "+quoteCH(table)+where, args...)
	if err != nil {
		return nil, err
	}
	dataArgs := append(append([]any{}, args...), q.PageSize, (q.PageNum-1)*q.PageSize)
	rows, err := s.query(ctx, "SELECT * FROM "+quoteCH(table)+where+order+" LIMIT ? OFFSET ?", dataArgs...)
	if err != nil {
		return nil, err
	}
	return map[string]any{"rows": rows, "total": counts[0]["total"], "columns": names}, nil
}

func quoteCH(name string) string { return "`" + strings.ReplaceAll(name, "`", "``") + "`" }

func (s *ClickHouseService) GetCreateSQL(ctx context.Context, table string) (map[string]any, error) {
	if err := s.validateTable(ctx, table); err != nil {
		return nil, err
	}
	rows, err := s.query(ctx, "SHOW CREATE TABLE "+quoteCH(table))
	if err != nil {
		return nil, err
	}
	return map[string]any{"tableName": table, "createSql": rows[0]["statement"]}, nil
}

func (s *ClickHouseService) schema(ctx context.Context) ([]map[string]any, map[string][]ChSchemaColumn, error) {
	tables, err := s.query(ctx, `SELECT name AS tableName, engine, engine_full AS engineFull,
	 partition_key AS partitionKey, sorting_key AS sortingKey, primary_key AS primaryKey,
	 sampling_key AS samplingKey, create_table_query AS createTableSql
	 FROM system.tables WHERE database=currentDatabase() ORDER BY name`)
	if err != nil {
		return nil, nil, err
	}
	cols, err := s.query(ctx, `SELECT table AS tableName, name, type, default_kind AS defaultKind,
	 default_expression AS defaultExpression FROM system.columns WHERE database=currentDatabase() ORDER BY table, position`)
	if err != nil {
		return nil, nil, err
	}
	grouped := make(map[string][]ChSchemaColumn)
	for _, c := range cols {
		table := fmt.Sprint(c["tableName"])
		grouped[table] = append(grouped[table], ChSchemaColumn{fmt.Sprint(c["name"]), fmt.Sprint(c["type"]), fmt.Sprint(c["defaultKind"]), fmt.Sprint(c["defaultExpression"])})
	}
	return tables, grouped, nil
}

func (s *ClickHouseService) GetSchemaSnapshot(ctx context.Context) (map[string]any, error) {
	tables, cols, err := s.schema(ctx)
	if err != nil {
		return nil, err
	}
	out := make([]map[string]any, 0)
	for _, t := range tables {
		if t["engine"] == "MaterializedView" || t["engine"] == "View" {
			continue
		}
		t["columns"] = nonNilColumns(cols[fmt.Sprint(t["tableName"])])
		t["ttlExpression"] = chClause(fmt.Sprint(t["createTableSql"]), "TTL", []string{"SETTINGS"})
		out = append(out, t)
	}
	return map[string]any{"database": s.Database, "tables": out}, nil
}
