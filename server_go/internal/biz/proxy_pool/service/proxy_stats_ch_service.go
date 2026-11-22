package proxyservice

import (
	"context"
	"database/sql"
	"fmt"
	"strings"
	"sync/atomic"
	"time"

	"server_go/pkg/logger"
	"server_go/pkg/utils"

	_ "github.com/ClickHouse/clickhouse-go/v2"
)

var statsLog = logger.Named("ProxyStats")

// ProxyStatsChService 代理池 ClickHouse 统计服务
type ProxyStatsChService struct {
	db      *sql.DB
	enabled atomic.Bool
	tenantID *int
}

func (s *ProxyStatsChService) ForTenant(tenantID *int) *ProxyStatsChService {
	scoped := &ProxyStatsChService{db: s.db, tenantID: tenantID}
	scoped.enabled.Store(s.enabled.Load())
	return scoped
}

func (s *ProxyStatsChService) tenantFilter() string {
	if s.tenantID == nil { return "1=1" }
	return fmt.Sprintf("tenant_id = %d", *s.tenantID)
}

func NewProxyStatsChService(dsn string) *ProxyStatsChService {
	s := &ProxyStatsChService{}
	if dsn == "" {
		return s // 未配置：永久 disabled（静态条件，无需重探活）
	}
	db, err := sql.Open("clickhouse", dsn)
	if err != nil {
		statsLog.Warnf("[ProxyStatsCH] 连接失败: %v", err)
		return s
	}
	db.SetMaxOpenConns(5)
	db.SetMaxIdleConns(2)
	db.SetConnMaxLifetime(time.Hour)
	s.db = db // 连接池惰性建连，先持有句柄；ping 失败也保留，靠后台重探活自愈

	if s.probe() {
		statsLog.Infof("[ProxyStatsCH] ClickHouse 连接成功")
	} else {
		// 启动期 CH 不可用不永久禁用：后台 30s 重探活，恢复后自愈（对齐 NestJS clickhouse.service 30s 重试，无需重启进程）
		statsLog.Warnf("[ProxyStatsCH] ClickHouse 暂不可用，后台 30s 重试探活")
		go s.retryProbe()
	}
	return s
}

// probe 探活一次，ping 通则置 enabled=true（单向 false->true，运行中瞬时失败不回翻，对齐 NestJS）
func (s *ProxyStatsChService) probe() bool {
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	if err := s.db.PingContext(ctx); err != nil {
		return false
	}
	s.enabled.Store(true)
	return true
}

// retryProbe 后台每 30s 重探活直到成功（CH 启动期不可用、恢复后自愈）
func (s *ProxyStatsChService) retryProbe() {
	ticker := time.NewTicker(30 * time.Second)
	defer ticker.Stop()
	for range ticker.C {
		if s.probe() {
			statsLog.Infof("[ProxyStatsCH] ClickHouse 重连成功")
			return
		}
	}
}

// Enabled 返回 ClickHouse 统计服务是否可用（已连接并 ping 通）
func (s *ProxyStatsChService) Enabled() bool {
	return s.enabled.Load()
}

// InsertRequestLogs 批量写入请求日志到 ClickHouse
func (s *ProxyStatsChService) InsertRequestLogs(entries []requestLogEntry) error {
	if !s.enabled.Load() || len(entries) == 0 {
		return nil
	}
	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	defer cancel()

	var builder strings.Builder
	builder.WriteString("INSERT INTO biz_proxy_request_log (event_time, tenant_id, proxy_id, context_key, success, latency_ms, error_type) VALUES ")
	args := make([]interface{}, 0, len(entries)*7)
	for i, e := range entries {
		if i > 0 {
			builder.WriteByte(',')
		}
		builder.WriteString("(?,?,?,?,?,?,?)")
		args = append(args, e.EventTime.Truncate(time.Minute), e.TenantID, e.ProxyID, e.ContextKey, e.Success, e.LatencyMs, e.ErrorType)
	}
	_, err := s.db.ExecContext(ctx, builder.String(), args...)
	return err
}

// InsertSwitchLogs 批量写入切换日志到 ClickHouse
func (s *ProxyStatsChService) InsertSwitchLogs(entries []switchLogEntry) error {
	if !s.enabled.Load() || len(entries) == 0 {
		return nil
	}
	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	defer cancel()

	var builder strings.Builder
	builder.WriteString("INSERT INTO biz_proxy_switch_log (event_time, tenant_id, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, reason, detail) VALUES ")
	args := make([]interface{}, 0, len(entries)*10)
	for i, e := range entries {
		if i > 0 {
			builder.WriteByte(',')
		}
		builder.WriteString("(?,?,?,?,?,?,?,?,?,?)")
		args = append(args, e.EventTime, e.TenantID, e.ProxyIDFrom, e.ProxyIDTo, e.ContextKey, e.SwitchSource, e.ChannelID, e.ChannelKeyID, e.Reason, e.Detail)
	}
	_, err := s.db.ExecContext(ctx, builder.String(), args...)
	return err
}

// timeRangeToInterval 将前端传入的 timeRange 转为 ClickHouse INTERVAL 表达式
func timeRangeToInterval(timeRange string) string {
	switch timeRange {
	case "1h":
		return "1 HOUR"
	case "6h":
		return "6 HOUR"
	case "24h":
		return "24 HOUR"
	case "7d":
		return "7 DAY"
	case "30d":
		return "30 DAY"
	default:
		return "1 HOUR"
	}
}

// timeBucket 根据 timeRange 选择时间桶粒度
func timeBucket(timeRange string) string {
	switch timeRange {
	case "1h", "6h":
		return "toStartOfMinute(event_time)"
	case "24h":
		return "toStartOfFiveMinutes(event_time)"
	default:
		return "toStartOfHour(event_time)"
	}
}

// QueryDashboard 统计仪表盘
func (s *ProxyStatsChService) QueryDashboard(timeRange string) (map[string]interface{}, error) {
	if !s.enabled.Load() {
		return map[string]interface{}{
			"errorStats": map[string]interface{}{"byProxy": []interface{}{}, "byContext": []interface{}{}}, "latencyTrend": []interface{}{},
			"trafficDist": []interface{}{}, "summary": map[string]interface{}{},
		}, nil
	}

	interval := timeRangeToInterval(timeRange)
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()

	// 错误统计
	errorStats, err := s.queryErrorStats(ctx, interval)
	if err != nil {
		return nil, err
	}
	// 延迟趋势
	latencyTrend, err := s.queryLatencyTrendAll(ctx, interval, timeRange)
	if err != nil {
		return nil, err
	}
	// 流量分布
	trafficDist, err := s.queryTrafficDist(ctx, interval)
	if err != nil {
		return nil, err
	}
	// 汇总
	summary, err := s.querySummary(ctx, interval)
	if err != nil {
		return nil, err
	}

	return map[string]interface{}{
		"errorStats":   errorStats,
		"latencyTrend": latencyTrend,
		"trafficDist":  trafficDist,
		"summary":      summary,
	}, nil
}

func (s *ProxyStatsChService) queryErrorStats(ctx context.Context, interval string) (map[string]interface{}, error) {
	byProxyQuery := fmt.Sprintf(`SELECT proxy_id, error_type, count() AS cnt
		FROM biz_proxy_request_log
		WHERE %s AND event_time >= now() - INTERVAL %s AND success = 0
		GROUP BY proxy_id, error_type
		ORDER BY proxy_id`, s.tenantFilter(), interval)

	byProxy := []map[string]interface{}{}
	rows, err := s.db.QueryContext(ctx, byProxyQuery)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	for rows.Next() {
		var proxyID uint32
		var errorType string
		var cnt uint64
		if err := rows.Scan(&proxyID, &errorType, &cnt); err != nil {
			statsLog.Warnf("[ProxyStatsCH] queryErrorStats byProxy scan: %v", err)
			continue
		}
		byProxy = append(byProxy, map[string]interface{}{
			"proxy_id": proxyID, "error_type": errorType, "cnt": cnt,
		})
	}

	byContextQuery := fmt.Sprintf(`SELECT context_key, error_type, count() AS cnt
		FROM biz_proxy_request_log
		WHERE %s AND event_time >= now() - INTERVAL %s AND success = 0
		GROUP BY context_key, error_type
		ORDER BY context_key`, s.tenantFilter(), interval)

	byContext := []map[string]interface{}{}
	rows2, err := s.db.QueryContext(ctx, byContextQuery)
	if err != nil {
		return nil, err
	}
	defer rows2.Close()
	for rows2.Next() {
		var contextKey, errorType string
		var cnt uint64
		if err := rows2.Scan(&contextKey, &errorType, &cnt); err != nil {
			statsLog.Warnf("[ProxyStatsCH] queryErrorStats byContext scan: %v", err)
			continue
		}
		byContext = append(byContext, map[string]interface{}{
			"context_key": contextKey, "error_type": errorType, "cnt": cnt,
		})
	}

	return map[string]interface{}{"byProxy": byProxy, "byContext": byContext}, nil
}

func (s *ProxyStatsChService) queryLatencyTrendAll(ctx context.Context, interval, timeRange string) ([]map[string]interface{}, error) {
	bucket := timeBucket(timeRange)
	query := fmt.Sprintf(`SELECT %s AS minute,
		avg(latency_ms) AS avg_latency,
		quantile(0.95)(latency_ms) AS p95,
		quantile(0.99)(latency_ms) AS p99,
		count() AS requests,
		countIf(success = 0) AS errors
		FROM biz_proxy_request_log
		WHERE %s AND event_time >= now() - INTERVAL %s
		GROUP BY minute ORDER BY minute`, bucket, s.tenantFilter(), interval)

	rows, err := s.db.QueryContext(ctx, query)
	if err != nil {
		return nil, err
	}
	defer rows.Close()

	var result []map[string]interface{}
	for rows.Next() {
		var minute time.Time
		var avgLatency, p95, p99 float64
		var requests, errors uint64
		if err := rows.Scan(&minute, &avgLatency, &p95, &p99, &requests, &errors); err != nil {
			statsLog.Warnf("[ProxyStatsCH] queryLatencyTrendAll scan: %v", err)
			continue
		}
		result = append(result, map[string]interface{}{
			"minute": minute.Format(time.RFC3339), "avg_latency": avgLatency,
			"p95": p95, "p99": p99, "requests": requests, "errors": errors,
		})
	}
	if result == nil {
		return []map[string]interface{}{}, nil
	}
	return result, nil
}

func (s *ProxyStatsChService) queryTrafficDist(ctx context.Context, interval string) ([]map[string]interface{}, error) {
	query := fmt.Sprintf(`SELECT proxy_id, count() AS requests
		FROM biz_proxy_request_log
		WHERE %s AND event_time >= now() - INTERVAL %s
		GROUP BY proxy_id ORDER BY requests DESC`, s.tenantFilter(), interval)

	rows, err := s.db.QueryContext(ctx, query)
	if err != nil {
		return nil, err
	}
	defer rows.Close()

	var result []map[string]interface{}
	for rows.Next() {
		var proxyID uint32
		var requests uint64
		if err := rows.Scan(&proxyID, &requests); err != nil {
			statsLog.Warnf("[ProxyStatsCH] queryTrafficDist scan: %v", err)
			continue
		}
		result = append(result, map[string]interface{}{
			"proxy_id": proxyID, "requests": requests,
		})
	}
	if result == nil {
		return []map[string]interface{}{}, nil
	}
	return result, nil
}

func (s *ProxyStatsChService) querySummary(ctx context.Context, interval string) (map[string]interface{}, error) {
	query := fmt.Sprintf(`SELECT count() AS total, countIf(success = 1) AS success,
		avg(latency_ms) AS avg_latency
		FROM biz_proxy_request_log
		WHERE %s AND event_time >= now() - INTERVAL %s`, s.tenantFilter(), interval)

	var total, success uint64
	var avgLatency float64
	if err := s.db.QueryRowContext(ctx, query).Scan(&total, &success, &avgLatency); err != nil {
		return nil, err
	}
	if total == 0 {
		return map[string]interface{}{"total": 0, "success": 0, "avg_latency": nil}, nil
	}
	return map[string]interface{}{
		"total": total, "success": success, "avg_latency": avgLatency,
	}, nil
}

// QueryLatencyTrend 单代理延迟趋势
func (s *ProxyStatsChService) QueryLatencyTrend(proxyID int, timeRange string, contextKey string) ([]map[string]interface{}, error) {
	if !s.enabled.Load() {
		return []map[string]interface{}{}, nil
	}

	interval := timeRangeToInterval(timeRange)
	bucket := timeBucket(timeRange)
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()

	contextFilter := ""
	var queryArgs []interface{}
	if contextKey != "" {
		contextFilter = "AND context_key = ?"
		queryArgs = append(queryArgs, contextKey)
	}

	query := fmt.Sprintf(`SELECT %s AS minute,
		avg(latency_ms) AS avg_latency,
		quantile(0.95)(latency_ms) AS p95,
		quantile(0.99)(latency_ms) AS p99,
		count() AS requests,
		countIf(success = 0) AS errors
		FROM biz_proxy_request_log
		WHERE %s AND proxy_id = %d AND event_time >= now() - INTERVAL %s %s
		GROUP BY minute ORDER BY minute`, bucket, s.tenantFilter(), proxyID, interval, contextFilter)

	rows, err := s.db.QueryContext(ctx, query, queryArgs...)
	if err != nil {
		return nil, err
	}
	defer rows.Close()

	var result []map[string]interface{}
	for rows.Next() {
		var minute time.Time
		var avgLatency, p95, p99 float64
		var requests, errors uint64
		if err := rows.Scan(&minute, &avgLatency, &p95, &p99, &requests, &errors); err != nil {
			statsLog.Warnf("[ProxyStatsCH] QueryLatencyTrend scan: %v", err)
			continue
		}
		result = append(result, map[string]interface{}{
			"minute": minute.Format(time.RFC3339), "avg_latency": avgLatency,
			"p95": p95, "p99": p99, "requests": requests, "errors": errors,
		})
	}
	if result == nil {
		return []map[string]interface{}{}, nil
	}
	return result, nil
}

// QuerySwitchLogs 代理切换日志
func (s *ProxyStatsChService) QuerySwitchLogs(proxyID int, switchSource, contextKey string, limit, offset int) (map[string]interface{}, error) {
	if !s.enabled.Load() {
		return map[string]interface{}{"rows": []interface{}{}, "total": 0}, nil
	}

	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()

	conditions := []string{s.tenantFilter()}
	var queryArgs []interface{}
	if proxyID > 0 {
		conditions = append(conditions, fmt.Sprintf("(proxy_id_from = %d OR proxy_id_to = %d)", proxyID, proxyID))
	}
	if switchSource != "" {
		conditions = append(conditions, "switch_source = ?")
		queryArgs = append(queryArgs, switchSource)
	}
	if contextKey != "" {
		conditions = append(conditions, "context_key = ?")
		queryArgs = append(queryArgs, contextKey)
	}

	where := "1=1"
	if len(conditions) > 0 {
		where = strings.Join(conditions, " AND ")
	}

	// 总数
	countQuery := fmt.Sprintf("SELECT count() FROM biz_proxy_switch_log WHERE %s", where)
	var total uint64
	if err := s.db.QueryRowContext(ctx, countQuery, queryArgs...).Scan(&total); err != nil {
		return nil, err
	}

	// 数据
	query := fmt.Sprintf(`SELECT event_time, proxy_id_from, proxy_id_to, context_key,
		switch_source, channel_id, channel_key_id, reason, detail
		FROM biz_proxy_switch_log WHERE %s
		ORDER BY event_time DESC LIMIT %d OFFSET %d`, where, limit, offset)

	rows, err := s.db.QueryContext(ctx, query, queryArgs...)
	if err != nil {
		return nil, err
	}
	defer rows.Close()

	var result []map[string]interface{}
	for rows.Next() {
		var eventTime time.Time
		var proxyFrom, proxyTo, channelID, channelKeyID uint32
		var ctxKey, source, reason, detail string
		if err := rows.Scan(&eventTime, &proxyFrom, &proxyTo, &ctxKey, &source, &channelID, &channelKeyID, &reason, &detail); err != nil {
			statsLog.Warnf("[ProxyStatsCH] QuerySwitchLogs scan: %v", err)
			continue
		}
		result = append(result, map[string]interface{}{
			"event_time": eventTime.Format(time.RFC3339Nano), "proxy_id_from": proxyFrom,
			"proxy_id_to": proxyTo, "context_key": ctxKey, "switch_source": source,
			"channel_id": channelID, "channel_key_id": channelKeyID,
			"reason": reason, "detail": detail,
		})
	}
	if result == nil {
		result = []map[string]interface{}{}
	}
	return map[string]interface{}{"rows": result, "total": total}, nil
}

// QueryContextHistory 单代理按 context_key 聚合历史
func (s *ProxyStatsChService) QueryContextHistory(proxyID int, timeRange string) ([]map[string]interface{}, error) {
	if !s.enabled.Load() {
		return []map[string]interface{}{}, nil
	}

	interval := timeRangeToInterval(timeRange)
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()

	query := fmt.Sprintf(`SELECT context_key,
		count() AS requests,
		countIf(success = 1) / count() AS success_rate,
		avg(latency_ms) AS avg_latency,
		countIf(success = 0) AS errors
		FROM biz_proxy_request_log
		WHERE %s AND proxy_id = %d AND event_time >= now() - INTERVAL %s
		GROUP BY context_key ORDER BY requests DESC`, s.tenantFilter(), proxyID, interval)

	rows, err := s.db.QueryContext(ctx, query)
	if err != nil {
		return nil, err
	}
	defer rows.Close()

	var result []map[string]interface{}
	for rows.Next() {
		var ctxKey string
		var requests, errors uint64
		var successRate, avgLatency float64
		if err := rows.Scan(&ctxKey, &requests, &successRate, &avgLatency, &errors); err != nil {
			statsLog.Warnf("[ProxyStatsCH] QueryContextHistory scan: %v", err)
			continue
		}
		result = append(result, map[string]interface{}{
			"context_key": ctxKey, "requests": requests,
			"success_rate": successRate, "avg_latency": avgLatency, "errors": errors,
		})
	}
	if result == nil {
		return []map[string]interface{}{}, nil
	}
	return result, nil
}

// ClearMonitorChecks 清理代理监控检查记录
func (s *ProxyStatsChService) ClearMonitorChecks(days int) error {
	if !s.enabled.Load() {
		return nil
	}
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	cutoff := time.Now().AddDate(0, 0, -days).Format(utils.TimeFormatDate)
	_, err := s.db.ExecContext(ctx, fmt.Sprintf("ALTER TABLE biz_proxy_request_log DELETE WHERE event_time < '%s'", cutoff))
	return err
}
