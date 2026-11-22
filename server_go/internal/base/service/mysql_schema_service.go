package service

import (
	"context"
	"fmt"
	"regexp"
	"sort"
	"strings"
	"time"

	"github.com/pingcap/tidb/pkg/parser"
	"github.com/pingcap/tidb/pkg/parser/ast"
	"github.com/pingcap/tidb/pkg/parser/format"
	_ "github.com/pingcap/tidb/pkg/parser/test_driver"
)

// init.sql 是唯一结构基准。使用 MySQL AST，不执行基线中的 DDL/DML。
func parseMySQLBaseline(content string) (map[string]*ast.CreateTableStmt, error) {
	nodes, _, err := parser.New().ParseSQL(content)
	if err != nil {
		return nil, err
	}
	tables := make(map[string]*ast.CreateTableStmt)
	for _, node := range nodes {
		switch n := node.(type) {
		case *ast.CreateTableStmt:
			if n.ReferTable != nil || n.Select != nil || n.Partition != nil {
				return nil, fmt.Errorf("基线表 %s 包含未支持的 LIKE/SELECT/分区定义", n.Table.Name.O)
			}
			tables[n.Table.Name.O] = n
		case *ast.AlterTableStmt:
			t := tables[n.Table.Name.O]
			if t == nil {
				return nil, fmt.Errorf("ALTER 缺少建表定义: %s", n.Table.Name.O)
			}
			for _, spec := range n.Specs {
				switch spec.Tp {
				case ast.AlterTableAddColumns:
					t.Cols = append(t.Cols, spec.NewColumns...)
				case ast.AlterTableAddConstraint:
					t.Constraints = append(t.Constraints, spec.Constraint)
				case ast.AlterTableDropIndex:
					kept := make([]*ast.Constraint, 0)
					for _, c := range t.Constraints {
						if c.Name != spec.Name {
							kept = append(kept, c)
						}
					}
					t.Constraints = kept
				case ast.AlterTableEnableKeys, ast.AlterTableDisableKeys: // dump 的数据导入提示，不属于结构
				default:
					return nil, fmt.Errorf("基线表 %s 包含未支持的 ALTER 类型 %d", n.Table.Name.O, spec.Tp)
				}
			}
		}
	}
	if len(tables) == 0 {
		return nil, fmt.Errorf("init.sql 未定义任何表")
	}
	return tables, nil
}

type mysqlRestorable interface {
	Restore(*format.RestoreCtx) error
}

func restoreMySQL(n mysqlRestorable) (string, error) {
	var b strings.Builder
	err := n.Restore(format.NewRestoreCtx(format.DefaultRestoreFlags, &b))
	return b.String(), err
}

type mysqlExpectedColumn struct {
	Name, Type, Comment, Extra, Collation, Definition string
	Nullable                                          bool
	Default                                           *string
}
type mysqlActualColumn struct {
	TableName, ColumnName, ColumnType, IsNullable, ColumnComment, Extra, CollationName string
	ColumnDefault                                                                      *string
}
type mysqlActualIndex struct {
	TableName, IndexName, ColumnName, IndexType, IndexComment, IsVisible string
	NonUnique                                                            int
	SeqInIndex                                                           int
	SubPart                                                              *int
	Collation                                                            string
}
type mysqlActualTable struct{ TableName, Engine, TableCollation, TableComment, RowFormat string }

func mysqlNormalizeType(s string) string {
	s = sqlCaseFold(strings.TrimSpace(s))
	s = regexp.MustCompile(`\b(tinyint|smallint|mediumint|int|bigint)\(\d+\)`).ReplaceAllString(s, "$1")
	s = strings.ReplaceAll(s, "integer", "int")
	s = regexp.MustCompile(`\b(datetime|timestamp|time)\(0\)`).ReplaceAllString(s, "$1")
	return s
}
func mysqlNormalizeDefault(s *string) string {
	if s == nil {
		return "<NULL>"
	}
	v := *s
	if strings.EqualFold(v, "current_timestamp()") || strings.EqualFold(v, "current_timestamp") {
		return "CURRENT_TIMESTAMP"
	}
	return v
}
func expectedMySQLColumn(c *ast.ColumnDef, tableCollation string, primary map[string]bool) (mysqlExpectedColumn, error) {
	typeSQL, err := restoreMySQL(c.Tp)
	if err != nil {
		return mysqlExpectedColumn{}, err
	}
	definition, err := restoreMySQL(c)
	if err != nil {
		return mysqlExpectedColumn{}, err
	}
	typeSQL = regexp.MustCompile(`(?i)\s+(CHARACTER SET|CHARSET|COLLATE)\b.*$`).ReplaceAllString(typeSQL, "")
	e := mysqlExpectedColumn{Name: c.Name.Name.O, Type: mysqlNormalizeType(typeSQL), Nullable: !primary[c.Name.Name.O], Collation: c.Tp.GetCollate(), Definition: definition}
	if e.Collation == "" {
		e.Collation = tableCollation
	}
	for _, o := range c.Options {
		switch o.Tp {
		case ast.ColumnOptionNotNull:
			e.Nullable = false
		case ast.ColumnOptionNull:
			e.Nullable = !primary[c.Name.Name.O]
		case ast.ColumnOptionPrimaryKey:
			e.Nullable = false
		case ast.ColumnOptionAutoIncrement:
			e.Extra = "auto_increment"
		case ast.ColumnOptionComment:
			if v, ok := o.Expr.(ast.ValueExpr); ok {
				e.Comment = fmt.Sprint(v.GetValue())
			}
		case ast.ColumnOptionDefaultValue:
			if v, ok := o.Expr.(ast.ValueExpr); ok {
				if v.GetValue() != nil {
					value := fmt.Sprint(v.GetValue())
					e.Default = &value
				}
			} else {
				value, err := restoreMySQL(o.Expr)
				if err != nil {
					return e, err
				}
				e.Default = &value
			}
		case ast.ColumnOptionOnUpdate:
			value, err := restoreMySQL(o.Expr)
			if err != nil {
				return e, err
			}
			e.Extra = strings.TrimSpace(e.Extra + " on update " + strings.ToLower(value))
		case ast.ColumnOptionGenerated:
			return e, fmt.Errorf("基线列 %s 含生成表达式，当前检查器不能忽略该定义", e.Name)
		}
	}
	return e, nil
}

func expectedMySQLIndex(c *ast.Constraint) (string, string, error) {
	name, kind := c.Name, "INDEX"
	switch c.Tp {
	case ast.ConstraintPrimaryKey:
		name = "PRIMARY"
		kind = "PRIMARY"
	case ast.ConstraintUniq, ast.ConstraintUniqKey, ast.ConstraintUniqIndex:
		kind = "UNIQUE"
	case ast.ConstraintKey, ast.ConstraintIndex:
	default:
		return "", "", fmt.Errorf("不支持的索引/约束类型 %d", c.Tp)
	}
	parts := make([]string, 0, len(c.Keys))
	for _, k := range c.Keys {
		value, err := restoreMySQL(k)
		if err != nil {
			return "", "", err
		}
		parts = append(parts, value)
	}
	return name, kind + "(" + strings.Join(parts, ",") + ")", nil
}

func mysqlIndexAttributes(c *ast.Constraint) (kind, comment string, visible bool) {
	kind, visible = "BTREE", true
	if c.Option != nil {
		if k := c.Option.Tp.String(); k != "" {
			kind = k
		}
		comment = c.Option.Comment
		visible = c.Option.Visibility != ast.IndexVisibilityInvisible
	}
	return
}

func (s *DatabaseService) GetSchemaDiff(ctx context.Context) (map[string]any, error) {
	content, err := readSharedBaseline("mysql", "init.sql")
	if err != nil {
		return nil, err
	}
	projection, err := readSharedBaseline("mysql", "schema_baseline.json")
	if err != nil {
		return nil, err
	}
	if _, err = ValidateMySQLManifest([]byte(content), []byte(projection)); err != nil {
		return nil, err
	}
	expected, err := parseMySQLBaseline(content)
	if err != nil {
		return nil, err
	}
	ctx, cancel := context.WithTimeout(ctx, 15*time.Second)
	defer cancel()
	db := s.DB.WithContext(ctx)
	var database string
	if err := db.Raw("SELECT DATABASE()").Scan(&database).Error; err != nil {
		return nil, err
	}
	var tables []mysqlActualTable
	var columns []mysqlActualColumn
	var indexes []mysqlActualIndex
	if err := db.Raw(`SELECT TABLE_NAME AS table_name, ENGINE AS engine, TABLE_COLLATION AS table_collation, TABLE_COMMENT AS table_comment, ROW_FORMAT AS row_format FROM information_schema.TABLES WHERE TABLE_SCHEMA=DATABASE() AND TABLE_TYPE='BASE TABLE' ORDER BY TABLE_NAME`).Scan(&tables).Error; err != nil {
		return nil, err
	}
	if err := db.Raw(`SELECT TABLE_NAME AS table_name, COLUMN_NAME AS column_name, COLUMN_TYPE AS column_type, IS_NULLABLE AS is_nullable, COLUMN_DEFAULT AS column_default, COLUMN_COMMENT AS column_comment, EXTRA AS extra, IFNULL(COLLATION_NAME,'') AS collation_name FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() ORDER BY TABLE_NAME, ORDINAL_POSITION`).Scan(&columns).Error; err != nil {
		return nil, err
	}
	if err := db.Raw(`SELECT TABLE_NAME AS table_name, INDEX_NAME AS index_name, NON_UNIQUE AS non_unique, SEQ_IN_INDEX AS seq_in_index, IFNULL(COLUMN_NAME,'') AS column_name, SUB_PART AS sub_part, INDEX_TYPE AS index_type, INDEX_COMMENT AS index_comment, IS_VISIBLE AS is_visible, IFNULL(COLLATION,'') AS collation FROM information_schema.STATISTICS WHERE TABLE_SCHEMA=DATABASE() ORDER BY TABLE_NAME, INDEX_NAME, SEQ_IN_INDEX`).Scan(&indexes).Error; err != nil {
		return nil, err
	}
	return diffMySQLSchema(database, expected, tables, columns, indexes)
}

func diffMySQLSchema(database string, expected map[string]*ast.CreateTableStmt, tables []mysqlActualTable, columns []mysqlActualColumn, indexes []mysqlActualIndex) (map[string]any, error) {
	statements := make([]map[string]any, 0)
	dangerous := 0
	add := func(sql, category string) {
		statements = append(statements, map[string]any{"index": len(statements), "sql": sql, "category": category})
		if category == "dangerous" {
			dangerous++
		}
	}
	at := make(map[string]mysqlActualTable)
	ac := make(map[string]map[string]mysqlActualColumn)
	ai := make(map[string]map[string][]mysqlActualIndex)
	for _, t := range tables {
		at[t.TableName] = t
	}
	for _, c := range columns {
		if ac[c.TableName] == nil {
			ac[c.TableName] = make(map[string]mysqlActualColumn)
		}
		ac[c.TableName][c.ColumnName] = c
	}
	for _, i := range indexes {
		if ai[i.TableName] == nil {
			ai[i.TableName] = make(map[string][]mysqlActualIndex)
		}
		ai[i.TableName][i.IndexName] = append(ai[i.TableName][i.IndexName], i)
	}
	names := make([]string, 0, len(expected))
	for name := range expected {
		names = append(names, name)
	}
	sort.Strings(names)
	for _, name := range names {
		t := expected[name]
		actual, exists := at[name]
		if !exists {
			query, err := restoreMySQL(t)
			if err != nil {
				return nil, err
			}
			add(query, "safe")
			continue
		}
		prefix := "ALTER TABLE " + quoteCH(name) + " "
		collation, engine, comment, rowFormat := "", "", "", ""
		for _, o := range t.Options {
			switch o.Tp {
			case ast.TableOptionCollate:
				collation = o.StrValue
			case ast.TableOptionEngine:
				engine = o.StrValue
			case ast.TableOptionComment:
				comment = o.StrValue
			case ast.TableOptionRowFormat:
				rowFormat = map[uint64]string{1: "DEFAULT", 2: "DYNAMIC", 3: "FIXED", 4: "COMPRESSED", 5: "REDUNDANT", 6: "COMPACT"}[o.UintValue]
			}
		}
		primary := make(map[string]bool)
		for _, c := range t.Constraints {
			if c.Tp == ast.ConstraintPrimaryKey {
				for _, k := range c.Keys {
					if k.Column != nil {
						primary[k.Column.Name.O] = true
					}
				}
			}
		}
		colNames := make(map[string]bool)
		for _, col := range t.Cols {
			e, err := expectedMySQLColumn(col, collation, primary)
			if err != nil {
				return nil, err
			}
			colNames[e.Name] = true
			a, ok := ac[name][e.Name]
			if !ok {
				add(prefix+"ADD COLUMN "+e.Definition, "safe")
				continue
			}
			extra := strings.ToLower(strings.TrimSpace(strings.ReplaceAll(a.Extra, "DEFAULT_GENERATED", "")))
			extra = strings.ReplaceAll(extra, "current_timestamp()", "current_timestamp")
			isText := a.CollationName != ""
			differs := e.Type != mysqlNormalizeType(a.ColumnType) || e.Nullable != (a.IsNullable == "YES") || mysqlNormalizeDefault(e.Default) != mysqlNormalizeDefault(a.ColumnDefault) || e.Comment != a.ColumnComment || strings.ReplaceAll(e.Extra, "current_timestamp()", "current_timestamp") != extra || (isText && e.Collation != "" && e.Collation != a.CollationName)
			if differs {
				add(prefix+"MODIFY COLUMN "+e.Definition, "dangerous")
			}
		}
		extraCols := make([]string, 0)
		for n := range ac[name] {
			if !colNames[n] {
				extraCols = append(extraCols, n)
			}
		}
		sort.Strings(extraCols)
		for _, n := range extraCols {
			add(prefix+"DROP COLUMN "+quoteCH(n), "dangerous")
		}
		idxNames := make(map[string]bool)
		for _, idx := range t.Constraints {
			n, def, err := expectedMySQLIndex(idx)
			if err != nil {
				return nil, err
			}
			idxNames[n] = true
			parts := ai[name][n]
			actualDef := ""
			if len(parts) > 0 {
				kind := "INDEX"
				if n == "PRIMARY" {
					kind = "PRIMARY"
				} else if parts[0].NonUnique == 0 {
					kind = "UNIQUE"
				}
				keys := make([]string, 0, len(parts))
				for _, p := range parts {
					k := quoteCH(p.ColumnName)
					if p.SubPart != nil {
						k += fmt.Sprintf("(%d)", *p.SubPart)
					}
					if p.Collation == "D" {
						k += " DESC"
					}
					keys = append(keys, k)
				}
				actualDef = kind + "(" + strings.Join(keys, ",") + ")"
			}
			kind, comment, visible := mysqlIndexAttributes(idx)
			attrsDiffer := len(parts) > 0 && (!strings.EqualFold(kind, parts[0].IndexType) || comment != parts[0].IndexComment || visible != (parts[0].IsVisible != "NO"))
			if def != actualDef || attrsDiffer {
				if len(parts) > 0 {
					drop := "DROP INDEX " + quoteCH(n)
					if n == "PRIMARY" {
						drop = "DROP PRIMARY KEY"
					}
					add(prefix+drop, "dangerous")
				}
				sql, err := restoreMySQL(idx)
				if err != nil {
					return nil, err
				}
				add(prefix+"ADD "+sql, "safe")
			}
		}
		extraIndexes := make([]string, 0)
		for n := range ai[name] {
			if !idxNames[n] {
				extraIndexes = append(extraIndexes, n)
			}
		}
		sort.Strings(extraIndexes)
		for _, n := range extraIndexes {
			clause := "DROP INDEX " + quoteCH(n)
			if n == "PRIMARY" {
				clause = "DROP PRIMARY KEY"
			}
			add(prefix+clause, "dangerous")
		}
		if engine != "" && !strings.EqualFold(engine, actual.Engine) {
			add(prefix+"ENGINE="+engine, "dangerous")
		}
		if collation != "" && collation != actual.TableCollation {
			add(prefix+"COLLATE="+collation, "dangerous")
		}
		if comment != actual.TableComment {
			add(prefix+"COMMENT='"+strings.ReplaceAll(strings.ReplaceAll(comment, "\\", "\\\\"), "'", "''")+"'", "dangerous")
		}
		if rowFormat != "" && !strings.EqualFold(rowFormat, actual.RowFormat) {
			add(prefix+"ROW_FORMAT="+rowFormat, "dangerous")
		}
	}
	extraTables := make([]string, 0)
	for name := range at {
		if expected[name] == nil {
			extraTables = append(extraTables, name)
		}
	}
	sort.Strings(extraTables)
	for _, name := range extraTables {
		add("DROP TABLE "+quoteCH(name), "dangerous")
	}
	return map[string]any{"database": database, "baseline": "init.sql", "total": len(statements), "dangerousCount": dangerous, "statements": statements}, nil
}
