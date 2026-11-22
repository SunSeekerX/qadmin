package observability

import (
	"context"
	"database/sql"
	"fmt"
	clickhouse "github.com/ClickHouse/clickhouse-go/v2"
	"sort"
	"strings"
	"time"
)

type logStorage struct{ db *sql.DB }

var storage *logStorage

func parameterContext(ctx context.Context, params map[string]any) context.Context {
	values := clickhouse.Parameters{}
	for key, value := range params {
		values[key] = fmt.Sprint(value)
	}
	return clickhouse.Context(ctx, clickhouse.WithParameters(values))
}
func (s *logStorage) query(ctx context.Context, query string, params map[string]any) ([]map[string]any, error) {
	if s == nil || s.db == nil {
		return nil, fmt.Errorf("ClickHouse未配置")
	}
	ctx, cancel := context.WithTimeout(ctx, 8*time.Second)
	defer cancel()
	ctx = parameterContext(ctx, params)
	rows, err := s.db.QueryContext(ctx, query)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	cols, err := rows.Columns()
	if err != nil {
		return nil, err
	}
	result := make([]map[string]any, 0)
	for rows.Next() {
		values := make([]any, len(cols))
		dest := make([]any, len(cols))
		for i := range values {
			dest[i] = &values[i]
		}
		if err = rows.Scan(dest...); err != nil {
			return nil, err
		}
		row := map[string]any{}
		for i, key := range cols {
			value := values[i]
			switch v := value.(type) {
			case []byte:
				value = string(v)
			case time.Time:
				value = v.UTC().Format("2006-01-02 15:04:05.000")
			}
			row[key] = value
		}
		result = append(result, row)
	}
	return result, rows.Err()
}
func (s *logStorage) command(ctx context.Context, query string, params map[string]any) error {
	if s == nil || s.db == nil {
		return fmt.Errorf("ClickHouse未配置")
	}
	ctx = parameterContext(ctx, params)
	_, err := s.db.ExecContext(ctx, query)
	return err
}
func (s *logStorage) insert(ctx context.Context, table string, rows []map[string]any) error {
	if len(rows) == 0 {
		return nil
	}
	if s == nil || s.db == nil {
		return fmt.Errorf("ClickHouse未配置")
	}
	keys := make([]string, 0, len(rows[0]))
	for key := range rows[0] {
		keys = append(keys, key)
	}
	sort.Strings(keys)
	columns := make([]string, len(keys))
	marks := make([]string, len(keys))
	for i, key := range keys {
		columns[i] = "`" + key + "`"
		marks[i] = "?"
	}
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return err
	}
	defer tx.Rollback()
	stmt, err := tx.PrepareContext(ctx, "INSERT INTO "+table+" ("+strings.Join(columns, ",")+") VALUES ("+strings.Join(marks, ",")+")")
	if err != nil {
		return err
	}
	defer stmt.Close()
	for _, row := range rows {
		values := make([]any, len(keys))
		for i, key := range keys {
			value := row[key]
			if key == "event_time" || key == "occurred_at" {
				parsed, parseErr := time.Parse(time.RFC3339Nano, fmt.Sprint(value))
				if parseErr != nil {
					return parseErr
				}
				value = parsed
			}
			switch key {
			case "user_id", "duration_ms", "threshold_ms", "business_code":
				value = uint32(toInt64(value))
			case "status_code":
				value = uint16(toInt64(value))
			case "is_slow", "aborted":
				value = uint8(toInt64(value))
			}
			values[i] = value
		}
		if _, err = stmt.ExecContext(ctx, values...); err != nil {
			return err
		}
	}
	return tx.Commit()
}
