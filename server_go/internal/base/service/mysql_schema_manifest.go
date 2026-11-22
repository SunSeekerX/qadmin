package service

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"sort"
	"strings"

	"github.com/pingcap/tidb/pkg/parser/ast"
)

// MySQLBaselineManifest 是 init.sql 的生成投影，不是第二个手工维护的结构源。
// Nest/Rust 共享该投影，避免引入三套不同的 MySQL 语法解析器；请求时必须校验源文件摘要。
type MySQLBaselineManifest struct {
	Version int                  `json:"version"`
	SHA256  string               `json:"sha256"`
	Tables  []MySQLBaselineTable `json:"tables"`
}
type MySQLBaselineTable struct {
	Name      string                `json:"name"`
	CreateSQL string                `json:"createSql"`
	Engine    string                `json:"engine"`
	Collation string                `json:"collation"`
	Comment   string                `json:"comment"`
	RowFormat string                `json:"rowFormat"`
	Columns   []MySQLBaselineColumn `json:"columns"`
	Indexes   []MySQLBaselineIndex  `json:"indexes"`
}
type MySQLBaselineColumn struct {
	Name       string  `json:"name"`
	Type       string  `json:"type"`
	Nullable   bool    `json:"nullable"`
	Default    *string `json:"default"`
	Comment    string  `json:"comment"`
	Extra      string  `json:"extra"`
	Collation  string  `json:"collation"`
	Definition string  `json:"definition"`
}
type MySQLBaselineIndex struct {
	Name       string `json:"name"`
	Signature  string `json:"signature"`
	Definition string `json:"definition"`
	Type       string `json:"type"`
	Comment    string `json:"comment"`
	Visible    bool   `json:"visible"`
}

func CompileMySQLBaseline(content []byte) ([]byte, error) {
	content = bytes.ReplaceAll(content, []byte("\r\n"), []byte("\n"))
	tables, err := parseMySQLBaseline(string(content))
	if err != nil {
		return nil, err
	}
	hash := sha256.Sum256(content)
	manifest := MySQLBaselineManifest{Version: 1, SHA256: hex.EncodeToString(hash[:]), Tables: make([]MySQLBaselineTable, 0, len(tables))}
	names := make([]string, 0, len(tables))
	for name := range tables {
		names = append(names, name)
	}
	sort.Strings(names)
	for _, name := range names {
		t := tables[name]
		sql, err := restoreMySQL(t)
		if err != nil {
			return nil, err
		}
		out := MySQLBaselineTable{Name: name, CreateSQL: sql, Columns: make([]MySQLBaselineColumn, 0), Indexes: make([]MySQLBaselineIndex, 0)}
		for _, o := range t.Options {
			switch o.Tp {
			case ast.TableOptionEngine:
				out.Engine = o.StrValue
			case ast.TableOptionCollate:
				out.Collation = o.StrValue
			case ast.TableOptionComment:
				out.Comment = o.StrValue
			case ast.TableOptionRowFormat:
				out.RowFormat = map[uint64]string{ast.RowFormatDefault: "DEFAULT", ast.RowFormatDynamic: "DYNAMIC", ast.RowFormatFixed: "FIXED", ast.RowFormatCompressed: "COMPRESSED", ast.RowFormatRedundant: "REDUNDANT", ast.RowFormatCompact: "COMPACT"}[o.UintValue]
			}
		}
		primary := make(map[string]bool)
		for _, idx := range t.Constraints {
			if idx.Tp == ast.ConstraintPrimaryKey {
				for _, k := range idx.Keys {
					if k.Column != nil {
						primary[k.Column.Name.O] = true
					}
				}
			}
		}
		for _, col := range t.Cols {
			c, err := expectedMySQLColumn(col, out.Collation, primary)
			if err != nil {
				return nil, err
			}
			out.Columns = append(out.Columns, MySQLBaselineColumn{c.Name, c.Type, c.Nullable, c.Default, c.Comment, c.Extra, c.Collation, c.Definition})
		}
		for _, idx := range t.Constraints {
			n, sig, err := expectedMySQLIndex(idx)
			if err != nil {
				return nil, err
			}
			def, err := restoreMySQL(idx)
			if err != nil {
				return nil, err
			}
			kind, comment, visible := mysqlIndexAttributes(idx)
			out.Indexes = append(out.Indexes, MySQLBaselineIndex{Name: n, Signature: sig, Definition: def, Type: kind, Comment: comment, Visible: visible})
		}
		manifest.Tables = append(manifest.Tables, out)
	}
	b, err := json.MarshalIndent(manifest, "", "  ")
	if err != nil {
		return nil, err
	}
	return append(b, '\n'), nil
}

func ValidateMySQLManifest(content, projection []byte) (*MySQLBaselineManifest, error) {
	content = bytes.ReplaceAll(content, []byte("\r\n"), []byte("\n"))
	var manifest MySQLBaselineManifest
	if err := json.Unmarshal(projection, &manifest); err != nil {
		return nil, err
	}
	hash := sha256.Sum256(content)
	if manifest.Version != 1 || !strings.EqualFold(manifest.SHA256, hex.EncodeToString(hash[:])) {
		return nil, fmt.Errorf("init.sql 基线投影过期，请在 server_go 运行 go run ./cmd/schema_baseline")
	}
	return &manifest, nil
}
