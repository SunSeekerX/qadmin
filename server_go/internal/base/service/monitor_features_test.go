package service

import (
	"bytes"
	"context"
	"encoding/base64"
	"encoding/json"
	"os"
	"path/filepath"
	"reflect"
	"runtime"
	"strings"
	"testing"
	"time"

	"github.com/DATA-DOG/go-sqlmock"
	"github.com/alicebob/miniredis/v2"
	"github.com/go-redis/redis/v8"
	"github.com/google/pprof/profile"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
)

func TestClickHouseBaselineAndQuotedExpressions(t *testing.T) {
	t.Chdir("../../..")
	content, err := readSharedBaseline("clickhouse", "clickhouse_ddl.sql")
	if err != nil {
		t.Fatal(err)
	}
	tables, mvs, err := parseCHDDL(string(bytes.ReplaceAll([]byte(content), []byte("__DB__"), []byte("fixture"))), "fixture")
	if err != nil {
		t.Fatal(err)
	}
	expected := []string{
		"biz_proxy_request_log", "qadmin_cron_log", "biz_proxy_switch_log", "mon_api_access_log",
		"mon_error_log", "mon_frontend_event", "mon_frontend_hourly", "mon_frontend_hour_commit",
	}
	for _, name := range expected {
		if tables[name] == nil || len(tables[name].Columns) == 0 {
			t.Fatalf("missing table or columns: %s", name)
		}
	}
	if len(tables) != len(expected) || len(mvs) != 0 || len(tables["biz_proxy_request_log"].Columns) != 7 {
		t.Fatalf("unexpected baseline: %#v", tables)
	}
	ddl := `CREATE TABLE fixture.test (id UInt64, value String DEFAULT 'A, b; c', nested Tuple(x UInt8, y String)) ENGINE=MergeTree() ORDER BY id TTL toDate(id) + INTERVAL 7 DAY DELETE;`
	parsed, _, err := parseCHDDL(ddl, "fixture")
	if err != nil {
		t.Fatal(err)
	}
	if got := parsed["test"].Columns[1].DefaultExpression; got != "'A, b; c'" {
		t.Fatalf("quoted expression corrupted: %s", got)
	}
	if chNormalize("DEFAULT 'a b'") == chNormalize("DEFAULT 'ab'") {
		t.Fatal("literal whitespace lost")
	}
	if chNormalizeTTL("toDate(event_time) + INTERVAL 7 DAY DELETE") != chNormalizeTTL("toDate(event_time) + toIntervalDay(7)") {
		t.Fatal("equivalent TTL reported as drift")
	}
	quoted := "CREATE TABLE `other`.`src` (id UInt32, -- comment\n value String DEFAULT 'a -- b') ENGINE=MergeTree() ORDER BY id; CREATE TABLE `fixture`.`clone` AS `other`.`src`;"
	clones, _, err := parseCHDDL(quoted, "fixture")
	if err != nil {
		t.Fatal(err)
	}
	if len(clones["clone"].Columns) != 2 || !strings.HasPrefix(clones["clone"].SQL, "CREATE TABLE IF NOT EXISTS `fixture`.`clone`") {
		t.Fatalf("clone leaked source database: %#v", clones["clone"])
	}
}

func TestCPUProfileCrossWorkerBus(t *testing.T) {
	logger.Init("error", "development")
	server := miniredis.RunT(t)
	rds := redis.NewClient(&redis.Options{Addr: server.Addr()})
	defer rds.Close()
	worker := &MonitorService{Redis: rds, workerID: "fixture_worker_go", processID: os.Getpid(), startTime: time.Now()}
	worker.startProfileBus()
	defer worker.profileCancel()
	worker.registerWorker()
	requester := &MonitorService{Redis: rds, workerID: "fixture_requester_go"}
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	result, err := requester.DispatchCPUProfile(ctx, worker.workerID, 1, 10, true)
	if err != nil {
		t.Fatal(err)
	}
	r := result.(map[string]any)
	if r["error"] != nil || r["workerId"] != worker.workerID || r["rawFormat"] != "pprof" {
		t.Fatalf("bad directed profile: %#v", r)
	}
	for _, key := range server.Keys() {
		if strings.HasPrefix(key, rediskey.DiagPrefix+"profile:result:") {
			t.Fatal("consumed result left behind", key)
		}
	}
}

func TestExecuteClickHouseDDLTargetsOnlyConfiguredDatabaseAndAddsMissingColumns(t *testing.T) {
	t.Chdir(t.TempDir())
	dir := filepath.Join("server_data", "shared", "clickhouse")
	if err := os.MkdirAll(dir, 0o777); err != nil {
		t.Fatal(err)
	}
	ddl := `CREATE DATABASE IF NOT EXISTS other;
CREATE TABLE IF NOT EXISTS other.wrong (id UInt32) ENGINE=MergeTree() ORDER BY id;
CREATE TABLE IF NOT EXISTS fixture.items (id UInt32, value String DEFAULT 'a') ENGINE=MergeTree() ORDER BY id;`
	if err := os.WriteFile(filepath.Join(dir, "clickhouse_ddl.sql"), []byte(ddl), 0o777); err != nil {
		t.Fatal(err)
	}
	db, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	mock.ExpectExec("CREATE TABLE IF NOT EXISTS fixture.items").WillReturnResult(sqlmock.NewResult(0, 0))
	mock.ExpectQuery("SELECT name AS tableName, engine").WillReturnRows(sqlmock.NewRows([]string{"tableName", "engine", "engineFull", "partitionKey", "sortingKey", "primaryKey", "samplingKey", "createTableSql"}).AddRow("items", "MergeTree", "MergeTree ORDER BY id", "", "id", "id", "", "CREATE TABLE fixture.items (id UInt32) ENGINE=MergeTree ORDER BY id"))
	mock.ExpectQuery("SELECT table AS tableName, name, type").WillReturnRows(sqlmock.NewRows([]string{"tableName", "name", "type", "defaultKind", "defaultExpression"}).AddRow("items", "id", "UInt32", "", ""))
	mock.ExpectExec("ALTER TABLE `fixture`.`items` ADD COLUMN IF NOT EXISTS `value` String DEFAULT 'a'").WillReturnResult(sqlmock.NewResult(0, 0))
	result, err := (&ClickHouseService{DB: db, Database: "fixture"}).ExecuteDDL(context.Background())
	if err != nil {
		t.Fatal(err)
	}
	if result["executed"] != 2 || result["skipped"] != 2 || len(result["errors"].([]map[string]string)) != 0 {
		t.Fatalf("unexpected DDL scope/results: %#v", result)
	}
	if err = mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}

func TestClickHousePaginationSupportsConfigured1000Rows(t *testing.T) {
	db, mock, err := sqlmock.New()
	if err != nil {
		t.Fatal(err)
	}
	defer db.Close()
	mock.ExpectQuery("SELECT name FROM system.tables").WithArgs("items").WillReturnRows(sqlmock.NewRows([]string{"name"}).AddRow("items"))
	mock.ExpectQuery("SELECT name AS columnName").WithArgs("items").WillReturnRows(sqlmock.NewRows([]string{"columnName", "columnType", "defaultKind", "defaultExpression", "comment", "isInSortingKey", "isInPrimaryKey", "isInPartitionKey"}).AddRow("id", "UInt32", "", "", "", 1, 1, 0))
	mock.ExpectQuery("SELECT count\\(\\) AS total FROM `items`").WillReturnRows(sqlmock.NewRows([]string{"total"}).AddRow(3000))
	mock.ExpectQuery("SELECT \\* FROM `items` ORDER BY `id` DESC LIMIT \\? OFFSET \\?").WithArgs(1000, 1000).WillReturnRows(sqlmock.NewRows([]string{"id"}).AddRow(1001))
	result, err := (&ClickHouseService{DB: db, Database: "fixture"}).GetData(context.Background(), "items", ChDataQuery{PageNum: 2, PageSize: 1000, OrderByColumn: "id"})
	if err != nil {
		t.Fatal(err)
	}
	if len(result["rows"].([]map[string]any)) != 1 {
		t.Fatal(result)
	}
	if err = mock.ExpectationsWereMet(); err != nil {
		t.Fatal(err)
	}
}

func TestMySQLBaselineProjectionAndSharedDiff(t *testing.T) {
	data, err := os.ReadFile("../../../../tests/fixtures/mysql_schema_diff.json")
	if err != nil {
		t.Fatal(err)
	}
	var f struct {
		SourceSQL, Database string
		Tables              []mysqlActualTable
		Columns             []mysqlActualColumn
		Indexes             []mysqlActualIndex
		Expected            map[string]any
	}
	if err = json.Unmarshal(data, &f); err != nil {
		t.Fatal(err)
	}
	baseline, err := parseMySQLBaseline(f.SourceSQL)
	if err != nil {
		t.Fatal(err)
	}
	got, err := diffMySQLSchema(f.Database, baseline, f.Tables, f.Columns, f.Indexes)
	if err != nil {
		t.Fatal(err)
	}
	encoded, _ := json.Marshal(got)
	var normalized map[string]any
	json.Unmarshal(encoded, &normalized)
	if !reflect.DeepEqual(normalized, f.Expected) {
		t.Fatalf("shared diff mismatch\ngot %s\nexpected %#v", encoded, f.Expected)
	}
	t.Chdir("../../..")
	source, err := readSharedBaseline("mysql", "init.sql")
	if err != nil {
		t.Fatal(err)
	}
	projection, err := readSharedBaseline("mysql", "schema_baseline.json")
	if err != nil {
		t.Fatal(err)
	}
	if _, err = ValidateMySQLManifest([]byte(source), []byte(projection)); err != nil {
		t.Fatal(err)
	}
	compiled, err := CompileMySQLBaseline([]byte(source))
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(compiled, []byte(projection)) {
		t.Fatal("generated baseline drift: run go run ./cmd/schema_baseline")
	}
	if _, err = ValidateMySQLManifest([]byte(source+"\n"), []byte(projection)); err == nil {
		t.Fatal("stale baseline was accepted")
	}
	if _, err = ValidateMySQLManifest([]byte(strings.ReplaceAll(source, "\n", "\r\n")), []byte(projection)); err != nil {
		t.Fatal("CRLF changed the semantic baseline", err)
	}
	if mysqlNormalizeType("ENUM('A','a')") == mysqlNormalizeType("ENUM('a','a')") {
		t.Fatal("case-sensitive enum values collapsed")
	}
}

func TestCPUProfileUsesCPUTimeAndOriginalData(t *testing.T) {
	fn := &profile.Function{ID: 1, Name: "fixture.hot", Filename: "fixture.go"}
	loc := &profile.Location{ID: 1, Line: []profile.Line{{Function: fn, Line: 12}}}
	p := &profile.Profile{SampleType: []*profile.ValueType{{Type: "samples", Unit: "count"}, {Type: "cpu", Unit: "nanoseconds"}}, Function: []*profile.Function{fn}, Location: []*profile.Location{loc}, Sample: []*profile.Sample{{Location: []*profile.Location{loc}, Value: []int64{50, 500_000_000}}}}
	var buf bytes.Buffer
	if err := p.Write(&buf); err != nil {
		t.Fatal(err)
	}
	got, err := parseCPUProfile(buf.Bytes(), 250*time.Millisecond, 10)
	if err != nil {
		t.Fatal(err)
	}
	if got["cpuMs"] != float64(500) || got["approxCPU"] != float64(200) || got["hot"].([]map[string]any)[0]["pct"] != float64(100) {
		t.Fatalf("wrong CPU denominator: %#v", got)
	}
	monitor := &MonitorService{workerID: "fixture", processID: os.Getpid()}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	done := make(chan struct{})
	go func() {
		defer close(done)
		for {
			select {
			case <-ctx.Done():
				return
			default:
				runtime.Gosched()
			}
		}
	}()
	result := monitor.RunCPUProfile(ctx, 1, 20, true)
	cancel()
	<-done
	if result["error"] != nil {
		t.Fatal(result["error"])
	}
	raw, err := base64.StdEncoding.DecodeString(result["raw"].(string))
	if err != nil {
		t.Fatal(err)
	}
	if _, err = profile.ParseData(raw); err != nil {
		t.Fatal(err)
	}
	if result["pid"] != os.Getpid() || result["rawFormat"] != "pprof" {
		t.Fatalf("bad profile contract: %#v", result)
	}
	cpuProfileLock.Lock()
	busy := monitor.RunCPUProfile(context.Background(), 1, 20, false)
	cpuProfileLock.Unlock()
	if busy["error"] == nil {
		t.Fatal("concurrent profile was accepted")
	}
}

func TestCPUProfileCancellationReleasesProfiler(t *testing.T) {
	monitor := &MonitorService{workerID: "cancel", processID: os.Getpid()}
	ctx, cancel := context.WithTimeout(context.Background(), 20*time.Millisecond)
	defer cancel()
	start := time.Now()
	result := monitor.RunCPUProfile(ctx, 60, 10, false)
	if result["error"] == nil || time.Since(start) > time.Second {
		t.Fatalf("profile did not honor cancellation: %#v", result)
	}
	if !cpuProfileLock.TryLock() {
		t.Fatal("profiler lock leaked")
	}
	cpuProfileLock.Unlock()
}
