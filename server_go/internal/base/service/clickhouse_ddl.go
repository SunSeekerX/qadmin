package service

import (
	"context"
	"fmt"
	"regexp"
	"sort"
	"strings"
	"time"

	"ariga.io/atlas/sql/migrate"
)

type ChSchemaColumn struct {
	Name              string `json:"name"`
	Type              string `json:"type"`
	DefaultKind       string `json:"defaultKind"`
	DefaultExpression string `json:"defaultExpression"`
}
type chTableDef struct {
	Columns                              []ChSchemaColumn
	Engine, Partition, Sorting, TTL, SQL string
}
type chMVDef struct{ Name, To, Select, SQL string }

var chCreate = regexp.MustCompile("(?is)^CREATE\\s+TABLE\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?`?(\\w+)`?\\.`?(\\w+)`?\\s*")
var chAlter = regexp.MustCompile("(?is)^ALTER\\s+TABLE\\s+`?(\\w+)`?\\.`?(\\w+)`?\\s+")
var chMV = regexp.MustCompile("(?is)^CREATE\\s+MATERIALIZED\\s+VIEW\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?`?(\\w+)`?\\.`?(\\w+)`?\\s+TO\\s+(?:`?\\w+`?\\.)?`?(\\w+)`?\\s+AS\\s+(SELECT\\b.+)")

func cleanCHSQL(s string) string {
	var b strings.Builder
	var quote byte
	for i := 0; i < len(s); i++ {
		c := s[i]
		if quote != 0 {
			b.WriteByte(c)
			if c == '\\' && i+1 < len(s) {
				i++
				b.WriteByte(s[i])
				continue
			}
			if c == quote {
				if i+1 < len(s) && s[i+1] == quote {
					i++
					b.WriteByte(s[i])
				} else {
					quote = 0
				}
			}
			continue
		}
		if c == '\'' || c == '"' || c == '`' {
			quote = c
			b.WriteByte(c)
			continue
		}
		if c == '#' || (c == '-' && i+1 < len(s) && s[i+1] == '-') {
			for i < len(s) && s[i] != '\n' {
				i++
			}
			b.WriteByte('\n')
			continue
		}
		if c == '/' && i+1 < len(s) && s[i+1] == '*' {
			i += 2
			for i+1 < len(s) && !(s[i] == '*' && s[i+1] == '/') {
				i++
			}
			i++
			b.WriteByte(' ')
			continue
		}
		b.WriteByte(c)
	}
	return strings.TrimSpace(strings.TrimSuffix(strings.TrimSpace(b.String()), ";"))
}

// splitSQLParts 切分 DDL 的顶层逗号；引号内的标点、转义与嵌套函数均不切分。
func splitSQLParts(s string) []string {
	out := make([]string, 0)
	start, depth := 0, 0
	var quote byte
	for i := 0; i < len(s); i++ {
		c := s[i]
		if quote != 0 {
			if c == '\\' {
				i++
				continue
			}
			if c == quote {
				if i+1 < len(s) && s[i+1] == quote {
					i++
				} else {
					quote = 0
				}
			}
			continue
		}
		if c == '\'' || c == '"' || c == '`' {
			quote = c
			continue
		}
		if c == '(' {
			depth++
		}
		if c == ')' {
			depth--
		}
		if c == ',' && depth == 0 {
			out = append(out, strings.TrimSpace(s[start:i]))
			start = i + 1
		}
	}
	if v := strings.TrimSpace(s[start:]); v != "" {
		out = append(out, v)
	}
	return out
}

func matchingParen(s string, start int) (int, error) {
	depth := 0
	var quote byte
	for i := start; i < len(s); i++ {
		c := s[i]
		if quote != 0 {
			if c == '\\' {
				i++
				continue
			}
			if c == quote {
				if i+1 < len(s) && s[i+1] == quote {
					i++
				} else {
					quote = 0
				}
			}
			continue
		}
		if c == '\'' || c == '"' || c == '`' {
			quote = c
			continue
		}
		if c == '(' {
			depth++
		}
		if c == ')' {
			depth--
			if depth == 0 {
				return i, nil
			}
		}
	}
	return 0, fmt.Errorf("DDL 括号不完整")
}

func chClause(s, keyword string, stops []string) string {
	// 只匹配引擎尾部（列中的字符串与类型不属于表级子句）。
	if loc := regexp.MustCompile(`(?i)\)\s*ENGINE\b`).FindStringIndex(s); loc != nil {
		s = s[loc[0]:]
	}
	re := regexp.MustCompile(`(?i)\b` + keyword + `\s+`)
	loc := re.FindStringIndex(s)
	if loc == nil {
		return ""
	}
	tail := s[loc[1]:]
	end := len(tail)
	for _, stop := range stops {
		if m := regexp.MustCompile(`(?i)\b` + stop + `\b`).FindStringIndex(tail); m != nil && m[0] < end {
			end = m[0]
		}
	}
	return strings.TrimSpace(strings.TrimSuffix(strings.TrimSpace(tail[:end]), ";"))
}

func parseChColumn(s string) (ChSchemaColumn, error) {
	m := regexp.MustCompile("^`?(\\w+)`?\\s+").FindStringSubmatchIndex(s)
	if m == nil {
		return ChSchemaColumn{}, fmt.Errorf("无法解析列定义: %s", s)
	}
	c := ChSchemaColumn{Name: s[m[2]:m[3]]}
	tail := strings.TrimSpace(s[m[1]:])
	pos, depth := 0, 0
	var quote byte
	for pos < len(tail) {
		x := tail[pos]
		if quote != 0 {
			if x == '\\' {
				pos += 2
				continue
			}
			if x == quote {
				quote = 0
			}
		} else {
			if x == '\'' || x == '"' {
				quote = x
			}
			if x == '(' {
				depth++
			}
			if x == ')' {
				depth--
			}
			if (x == ' ' || x == '\n' || x == '\t' || x == '\r') && depth == 0 {
				break
			}
		}
		pos++
	}
	c.Type = tail[:pos]
	rest := strings.TrimSpace(tail[pos:])
	if m := regexp.MustCompile(`(?is)^(DEFAULT|MATERIALIZED|ALIAS)\s+(.+?)(?:\s+(?:COMMENT|CODEC|TTL)\b.*)?$`).FindStringSubmatch(rest); m != nil {
		c.DefaultKind = strings.ToUpper(m[1])
		c.DefaultExpression = m[2]
	}
	if c.Type == "" {
		return c, fmt.Errorf("列 %s 缺少类型", c.Name)
	}
	return c, nil
}

func parseCHDDL(content, database string) (map[string]*chTableDef, []chMVDef, error) {
	stmts, err := migrate.Stmts(content)
	if err != nil {
		return nil, nil, err
	}
	all := make(map[string]*chTableDef)
	clones := make(map[string]string)
	mvs := make([]chMVDef, 0)
	for _, stmt := range stmts {
		s := cleanCHSQL(stmt.Text)
		if m := chMV.FindStringSubmatch(s); m != nil {
			if m[1] == database {
				mvs = append(mvs, chMVDef{m[2], m[3], m[4], s})
			}
			continue
		}
		m := chCreate.FindStringSubmatch(s)
		if m == nil {
			continue
		}
		key := m[1] + "." + m[2]
		tail := strings.TrimSpace(s[len(m[0]):])
		if clone := regexp.MustCompile("(?i)^AS\\s+`?(\\w+)`?\\.`?(\\w+)`?$").FindStringSubmatch(tail); clone != nil {
			clones[key] = clone[1] + "." + clone[2]
			continue
		}
		if !strings.HasPrefix(tail, "(") {
			return nil, nil, fmt.Errorf("不支持的建表定义: %s", key)
		}
		end, err := matchingParen(tail, 0)
		if err != nil {
			return nil, nil, err
		}
		def := &chTableDef{Columns: make([]ChSchemaColumn, 0), SQL: s}
		for _, line := range splitSQLParts(tail[1:end]) {
			if regexp.MustCompile(`(?i)^(INDEX|CONSTRAINT|PROJECTION)\b`).MatchString(line) {
				continue
			}
			col, err := parseChColumn(line)
			if err != nil {
				return nil, nil, err
			}
			def.Columns = append(def.Columns, col)
		}
		engine := regexp.MustCompile(`(?is)\bENGINE\s*=\s*(\w+(?:\([^)]*\))?)`).FindStringSubmatch(tail[end:])
		if engine == nil {
			return nil, nil, fmt.Errorf("表 %s 缺少引擎", key)
		}
		def.Engine = engine[1]
		def.Partition = chClause(s, "PARTITION BY", []string{"ORDER BY", "PRIMARY KEY", "SAMPLE BY", "TTL", "SETTINGS"})
		def.Sorting = chClause(s, "ORDER BY", []string{"PRIMARY KEY", "SAMPLE BY", "TTL", "SETTINGS"})
		def.TTL = chClause(s, "TTL", []string{"SETTINGS"})
		all[key] = def
	}
	for key, src := range clones {
		original := all[src]
		if original == nil {
			return nil, nil, fmt.Errorf("克隆表 %s 无源定义 %s", key, src)
		}
		copy := *original
		copy.Columns = append([]ChSchemaColumn{}, original.Columns...)
		parts := strings.SplitN(key, ".", 2)
		prefix := chCreate.FindStringIndex(original.SQL)
		copy.SQL = "CREATE TABLE IF NOT EXISTS " + quoteCH(parts[0]) + "." + quoteCH(parts[1]) + " " + original.SQL[prefix[1]:]
		all[key] = &copy
	}
	for _, stmt := range stmts {
		s := cleanCHSQL(stmt.Text)
		m := chAlter.FindStringSubmatch(s)
		if m == nil {
			continue
		}
		def := all[m[1]+"."+m[2]]
		if def == nil {
			continue
		}
		for _, part := range splitSQLParts(s[len(m[0]):]) {
			add := regexp.MustCompile(`(?is)^ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?(.+)$`).FindStringSubmatch(part)
			if add == nil {
				return nil, nil, fmt.Errorf("不支持的基线 ALTER: %s", part)
			}
			col, err := parseChColumn(add[1])
			if err != nil {
				return nil, nil, err
			}
			exists := false
			for _, c := range def.Columns {
				if c.Name == col.Name {
					exists = true
				}
			}
			if !exists {
				def.Columns = append(def.Columns, col)
			}
		}
	}
	out := make(map[string]*chTableDef)
	for key, def := range all {
		if strings.HasPrefix(key, database+".") {
			out[strings.TrimPrefix(key, database+".")] = def
		}
	}
	return out, mvs, nil
}

func nonNilColumns(v []ChSchemaColumn) []ChSchemaColumn {
	if v == nil {
		return []ChSchemaColumn{}
	}
	return v
}
func chNormalize(s string) string {
	var b strings.Builder
	var quote byte
	for i := 0; i < len(s); i++ {
		c := s[i]
		if quote != 0 {
			b.WriteByte(c)
			if c == '\\' && i+1 < len(s) {
				i++
				b.WriteByte(s[i])
				continue
			}
			if c == quote {
				if i+1 < len(s) && s[i+1] == quote {
					i++
					b.WriteByte(s[i])
				} else {
					quote = 0
				}
			}
			continue
		}
		if c == '\'' || c == '"' || c == '`' {
			quote = c
			b.WriteByte(c)
		} else if c != ' ' && c != '\n' && c != '\r' && c != '\t' {
			b.WriteByte(c)
		}
	}
	return b.String()
}

func sqlCaseFold(s string) string {
	var b strings.Builder
	var quote byte
	for i := 0; i < len(s); i++ {
		c := s[i]
		if quote != 0 {
			b.WriteByte(c)
			if c == '\\' && i+1 < len(s) {
				i++
				b.WriteByte(s[i])
				continue
			}
			if c == quote {
				if i+1 < len(s) && s[i+1] == quote {
					i++
					b.WriteByte(s[i])
				} else {
					quote = 0
				}
			}
			continue
		}
		if c == '\'' || c == '"' || c == '`' {
			quote = c
		} else if c >= 'A' && c <= 'Z' {
			c += 'a' - 'A'
		}
		b.WriteByte(c)
	}
	return b.String()
}
func chNormalizeKey(s string) string {
	s = strings.TrimSpace(strings.ReplaceAll(s, "`", ""))
	if strings.HasPrefix(s, "(") && strings.HasSuffix(s, ")") {
		s = s[1 : len(s)-1]
	}
	return chNormalize(s)
}
func chNormalizeType(s string) string {
	s = chNormalize(s)
	re := regexp.MustCompile(`Decimal(32|64|128|256)\((\d+)\)`)
	return re.ReplaceAllStringFunc(s, func(v string) string {
		m := re.FindStringSubmatch(v)
		p := map[string]string{"32": "9", "64": "18", "128": "38", "256": "76"}
		return "Decimal(" + p[m[1]] + "," + m[2] + ")"
	})
}
func chNormalizeTTL(s string) string {
	s = strings.ToLower(strings.Join(strings.Fields(s), " "))
	s = strings.TrimSuffix(s, " delete")
	re := regexp.MustCompile(`interval\s+(\d+)\s+(second|minute|hour|day|week|month|quarter|year)`)
	s = re.ReplaceAllString(s, "tointerval${2}(${1})")
	return chNormalize(s)
}
func chDifference(expected, actual string, norm func(string) string) any {
	if norm(expected) == norm(actual) {
		return nil
	}
	return map[string]string{"expected": expected, "actual": actual}
}

func (s *ClickHouseService) GetSchemaDiff(ctx context.Context) (map[string]any, error) {
	ddl, err := s.GetDdlContent()
	if err != nil {
		return nil, err
	}
	expected, mvs, err := parseCHDDL(ddl["content"].(string), s.Database)
	if err != nil {
		return nil, err
	}
	tables, cols, err := s.schema(ctx)
	if err != nil {
		return nil, err
	}
	actual := make(map[string]map[string]any)
	actualMV := make(map[string]map[string]any)
	for _, t := range tables {
		if t["engine"] == "MaterializedView" {
			actualMV[fmt.Sprint(t["tableName"])] = t
		} else if t["engine"] != "View" {
			actual[fmt.Sprint(t["tableName"])] = t
		}
	}
	names := make([]string, 0, len(expected))
	for n := range expected {
		names = append(names, n)
	}
	sort.Strings(names)
	diffs := make([]map[string]any, 0, len(names))
	for _, name := range names {
		e := expected[name]
		a, exists := actual[name]
		missing := make([]ChSchemaColumn, 0)
		types := make([]map[string]string, 0)
		defaults := make([]map[string]string, 0)
		extra := make([]string, 0)
		d := map[string]any{"tableName": name, "status": "ok", "engineDiff": nil, "sortingKeyDiff": nil, "partitionKeyDiff": nil, "ttlDiff": nil}
		am := make(map[string]ChSchemaColumn)
		for _, col := range cols[name] {
			am[col.Name] = col
		}
		em := make(map[string]bool)
		for _, col := range e.Columns {
			em[col.Name] = true
			ac, ok := am[col.Name]
			if !ok {
				missing = append(missing, col)
				continue
			}
			if chNormalizeType(col.Type) != chNormalizeType(ac.Type) {
				types = append(types, map[string]string{"name": col.Name, "expected": col.Type, "actual": ac.Type})
			}
			ed, ad := strings.TrimSpace(col.DefaultKind+" "+col.DefaultExpression), strings.TrimSpace(ac.DefaultKind+" "+ac.DefaultExpression)
			// 大小写保留：字符串默认值 'A' 与 'a' 并不等价。
			if chNormalize(ed) != chNormalize(ad) {
				defaults = append(defaults, map[string]string{"name": col.Name, "expected": ed, "actual": ad})
			}
		}
		for _, col := range cols[name] {
			if !em[col.Name] {
				extra = append(extra, col.Name)
			}
		}
		if !exists {
			d["status"] = "missing"
		} else {
			eng := fmt.Sprint(a["engineFull"])
			if loc := regexp.MustCompile(`(?i)\s+(PARTITION|ORDER|PRIMARY|SAMPLE|TTL|SETTINGS)\b`).FindStringIndex(eng); loc != nil {
				eng = eng[:loc[0]]
			}
			d["engineDiff"] = chDifference(e.Engine, eng, func(v string) string { return strings.TrimSuffix(chNormalize(v), "()") })
			d["sortingKeyDiff"] = chDifference(e.Sorting, fmt.Sprint(a["sortingKey"]), chNormalizeKey)
			d["partitionKeyDiff"] = chDifference(e.Partition, fmt.Sprint(a["partitionKey"]), chNormalizeKey)
			d["ttlDiff"] = chDifference(e.TTL, chClause(fmt.Sprint(a["createTableSql"]), "TTL", []string{"SETTINGS"}), chNormalizeTTL)
			if len(missing)+len(types)+len(defaults)+len(extra) > 0 || d["engineDiff"] != nil || d["sortingKeyDiff"] != nil || d["partitionKeyDiff"] != nil || d["ttlDiff"] != nil {
				d["status"] = "drift"
			}
		}
		d["missingColumns"] = missing
		d["typeChanges"] = types
		d["defaultChanges"] = defaults
		d["extraColumns"] = extra
		diffs = append(diffs, d)
	}
	unexpected := make([]string, 0)
	for n := range actual {
		if expected[n] == nil {
			unexpected = append(unexpected, n)
		}
	}
	sort.Strings(unexpected)
	mvDiffs := make([]map[string]any, 0)
	mvNames := make(map[string]bool)
	for _, mv := range mvs {
		mvNames[mv.Name] = true
		d := map[string]any{"name": mv.Name, "status": "missing", "toTableDiff": nil, "selectDiff": nil}
		if a, ok := actualMV[mv.Name]; ok {
			q := fmt.Sprint(a["createTableSql"])
			to := regexp.MustCompile("(?i)\\bTO\\s+(?:`?\\w+`?\\.)?`?(\\w+)`?").FindStringSubmatch(q)
			sel := regexp.MustCompile(`(?is)\bAS\s+(SELECT\b.+)`).FindStringSubmatch(q)
			at, as := "", ""
			if to != nil {
				at = to[1]
			}
			if sel != nil {
				as = sel[1]
			}
			d["toTableDiff"] = chDifference(mv.To, at, chNormalizeKey)
			d["selectDiff"] = chDifference(mv.Select, as, func(v string) string {
				v = strings.ReplaceAll(v, "`", "")
				v = strings.ReplaceAll(v, s.Database+".", "")
				return chNormalize(v)
			})
			d["status"] = "ok"
			if d["toTableDiff"] != nil || d["selectDiff"] != nil {
				d["status"] = "drift"
			}
		}
		mvDiffs = append(mvDiffs, d)
	}
	unexpectedMV := make([]string, 0)
	for n := range actualMV {
		if !mvNames[n] {
			unexpectedMV = append(unexpectedMV, n)
		}
	}
	sort.Strings(unexpectedMV)
	return map[string]any{"database": s.Database, "diffs": diffs, "unexpectedTables": unexpected, "mvDiffs": mvDiffs, "unexpectedMvs": unexpectedMV}, nil
}

func (s *ClickHouseService) ExecuteDDL(ctx context.Context) (map[string]any, error) {
	if s.DB == nil {
		return nil, fmt.Errorf("ClickHouse 未配置")
	}
	ddl, err := s.GetDdlContent()
	if err != nil {
		return nil, err
	}
	expected, _, err := parseCHDDL(ddl["content"].(string), s.Database)
	if err != nil {
		return nil, err
	}
	stmts, err := migrate.Stmts(ddl["content"].(string))
	if err != nil {
		return nil, err
	}
	total, executed, skipped := len(stmts), 0, 0
	warnings := make([]string, 0)
	failures := make([]map[string]string, 0)
	exec := func(query string) {
		c, cancel := context.WithTimeout(ctx, 30*time.Second)
		defer cancel()
		if _, err := s.DB.ExecContext(c, query); err != nil {
			monLog.Warnw("ClickHouse DDL 执行失败", "sql", query, "error", err)
			failures = append(failures, map[string]string{"sql": query, "error": err.Error()})
		} else {
			executed++
		}
	}
	for _, stmt := range stmts {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		q := cleanCHSQL(stmt.Text)
		target := ""
		if m := chCreate.FindStringSubmatch(q); m != nil {
			target = m[1]
			if target == s.Database {
				if def := expected[m[2]]; def != nil {
					q = def.SQL
				}
			}
		}
		if m := chAlter.FindStringSubmatch(q); m != nil {
			target = m[1]
		}
		if m := chMV.FindStringSubmatch(q); m != nil {
			target = m[1]
		}
		if target != s.Database {
			skipped++
			continue
		}
		exec(q)
	}
	diff, err := s.GetSchemaDiff(ctx)
	if err != nil {
		return nil, err
	}
	for _, d := range diff["diffs"].([]map[string]any) {
		if d["status"] == "missing" {
			continue
		}
		for _, col := range d["missingColumns"].([]ChSchemaColumn) {
			q := "ALTER TABLE " + quoteCH(s.Database) + "." + quoteCH(d["tableName"].(string)) + " ADD COLUMN IF NOT EXISTS " + quoteCH(col.Name) + " " + col.Type
			if col.DefaultKind != "" {
				q += " " + col.DefaultKind + " " + col.DefaultExpression
			}
			total++
			exec(q)
		}
		for _, field := range []string{"typeChanges", "defaultChanges", "engineDiff", "sortingKeyDiff", "partitionKeyDiff", "ttlDiff", "extraColumns"} {
			v := d[field]
			has := v != nil
			switch a := v.(type) {
			case []map[string]string:
				has = len(a) > 0
			case []string:
				has = len(a) > 0
			}
			if has {
				warnings = append(warnings, fmt.Sprintf("%s %s 存在差异，需人工处理；不自动修改或删除", d["tableName"], field))
			}
		}
	}
	for _, mv := range diff["mvDiffs"].([]map[string]any) {
		if mv["status"] != "ok" {
			warnings = append(warnings, fmt.Sprintf("物化视图 %s %s，需人工处理", mv["name"], mv["status"]))
		}
	}
	for _, key := range []string{"unexpectedTables", "unexpectedMvs"} {
		if names := diff[key].([]string); len(names) > 0 {
			warnings = append(warnings, key+": "+strings.Join(names, ", ")+"（不自动删除）")
		}
	}
	return map[string]any{"total": total, "executed": executed, "skipped": skipped, "warnings": warnings, "errors": failures}, nil
}
