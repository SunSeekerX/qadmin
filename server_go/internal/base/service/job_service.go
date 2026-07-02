package service

import (
	"context"
	"fmt"
	"strconv"
	"sync"
	"time"

	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"

	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

var jobLog = logger.Named("Job")

// 锁/补偿窗口 TTL（对齐 NestJS JobService）
const (
	jobWindowLockTTL   = 90 * time.Second   // 分钟桶锁 PX90s
	jobRunLockTTL      = time.Hour          // 禁止并发的运行锁
	jobMaxBackfillMins = 7 * 24 * 60        // misfire 补偿最多回溯 7 天，防 lastTick 损坏导致海量空转
)

// JobService DB 驱动的通用定时任务调度（对齐 NestJS mon_job.service.ts）
// 每 60s tick：到点的启用任务抢 qadmin:lock:cron:{jobId}:{minuteBucket} 锁，跨后端恰好执行一次
type JobService struct {
	DB    *gorm.DB
	Redis *redis.Client

	// handler 注册表：invoke_target -> 执行函数（tenantID=0 表示系统级/忽略租户）
	// 各后端各自实现同名 handler，本端未注册的交给实现了的后端执行
	mu       sync.RWMutex
	handlers map[string]func(tenantID int) error

	stop chan struct{}

	// 租户遍历（tenantScope='1' 用），由上层注入，保持 base→biz/tenant 依赖方向单向
	TenantIDList  func() ([]int, error)
	TenantEnabled func() bool
}

func NewJobService(db *gorm.DB, rdb *redis.Client) *JobService {
	s := &JobService{
		DB:       db,
		Redis:    rdb,
		handlers: make(map[string]func(int) error),
		stop:     make(chan struct{}),
	}
	// 内置 demo handler（移植 NestJS JobService demo，纯演示无副作用）
	s.handlers["demo"] = func(_ int) error {
		jobLog.Infof("demo 定时任务执行 %s", time.Now().UTC().Format(time.RFC3339))
		time.Sleep(10 * time.Second)
		return nil
	}
	return s
}

// RegisterHandler 注册命名 handler（启动装配期调用）
func (s *JobService) RegisterHandler(name string, fn func(tenantID int) error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.handlers[name] = fn
}

func (s *JobService) getHandler(name string) (func(int) error, bool) {
	s.mu.RLock()
	defer s.mu.RUnlock()
	h, ok := s.handlers[name]
	return h, ok
}

// ========== 调度循环 ==========

// Start 启动调度：对齐分钟边界后每 60s tick（缩小与 NestJS @Cron 的触发偏差）
func (s *JobService) Start() {
	go func() {
		// 对齐到下一分钟边界
		now := time.Now()
		wait := time.Until(now.Truncate(time.Minute).Add(time.Minute))
		select {
		case <-s.stop:
			return
		case <-time.After(wait):
		}
		s.safeTick()
		ticker := time.NewTicker(time.Minute)
		defer ticker.Stop()
		for {
			select {
			case <-s.stop:
				return
			case <-ticker.C:
				s.safeTick()
			}
		}
	}()
	jobLog.Info("[Job] 定时任务调度已启动")
}

func (s *JobService) Stop() {
	close(s.stop)
	jobLog.Info("[Job] 定时任务调度已停止")
}

func (s *JobService) safeTick() {
	defer func() {
		if r := recover(); r != nil {
			jobLog.Errorf("[Job] tick panic: %v", r)
		}
	}()
	s.tick()
}

// tick 每分钟一次：到点的启用任务抢分布式锁，跨后端恰好执行一次
func (s *JobService) tick() {
	ctx := context.Background()
	currentMinute := time.Now().Unix() / 60
	jobs, _, err := s.list(jobListOpts{Status: "0", PageNum: 1, PageSize: 100000})
	if err != nil {
		jobLog.Errorf("[Job] tick 查询任务失败: %v", err)
		return
	}
	for _, job := range jobs {
		buckets := s.dueMinuteBuckets(job.JobID, job.CronExpression, currentMinute, misfireOrDefault(job.MisfirePolicy))
		if len(buckets) == 0 {
			continue
		}
		handler, ok := s.getHandler(job.InvokeTarget)
		if !ok {
			continue // 本端未实现该 handler，交给实现了的后端
		}
		for _, bucket := range buckets {
			// 锁 key = qadmin:lock:cron:{jobId}:{minuteBucket}，SET NX PX90s，不释放靠 TTL 过期
			token, lockErr := rds.TryAcquire(ctx, s.Redis, rediskey.CronWindowLock(job.JobID, bucket), jobWindowLockTTL)
			if lockErr == rds.ErrLockNotAcquired {
				continue
			}
			if lockErr != nil {
				jobLog.Errorf("[Job] 抢锁失败 job=%d bucket=%d: %v", job.JobID, bucket, lockErr)
				continue
			}
			_ = token // 不释放，靠 TTL 过期
			jobCopy := job
			go func() {
				defer func() {
					if r := recover(); r != nil {
						jobLog.Errorf("[Job] %s 执行 panic: %v", jobCopy.JobName, r)
					}
				}()
				if _, e := s.runJob(jobCopy, handler); e != nil {
					jobLog.Errorf("[Job] %s 执行错误: %v", jobCopy.JobName, e)
				}
			}()
		}
		if e := s.Redis.Set(ctx, rediskey.CronLastTickMinute(job.JobID), strconv.FormatInt(currentMinute, 10), 0).Err(); e != nil {
			jobLog.Errorf("[Job] 写 lastTick 失败 job=%d: %v", job.JobID, e)
		}
	}
}

// dueMinuteBuckets 返回本轮应执行的 minute buckets（对齐 NestJS dueMinuteBuckets）
// 3=放弃执行仅当前分钟；2=补最近一个漏跑；1=补齐上轮 tick 后所有漏跑窗口
func (s *JobService) dueMinuteBuckets(jobID int, expr string, currentMinute int64, misfire string) []int64 {
	expr5 := NormalizeCron(expr)
	stored, err := s.Redis.Get(context.Background(), rediskey.CronLastTickMinute(jobID)).Result()
	lastTick := int64(-1)
	if err == nil {
		if v, e := strconv.ParseInt(stored, 10, 64); e == nil {
			lastTick = v
		}
	}
	startMinute := currentMinute
	if lastTick >= 0 {
		startMinute = lastTick + 1
		if startMinute < 0 {
			startMinute = 0
		}
		if floor := currentMinute - jobMaxBackfillMins; startMinute < floor {
			startMinute = floor // Go 安全边界：lastTick 损坏/长期停机时限制回溯量
		}
	}
	var missed []int64
	for bucket := startMinute; bucket < currentMinute; bucket++ {
		if CronMatchesMinute(expr5, time.Unix(bucket*60+59, 0)) {
			missed = append(missed, bucket)
		}
	}
	currentDue := CronMatchesMinute(expr5, time.Unix(currentMinute*60+59, 0))
	switch misfire {
	case "1":
		if currentDue {
			return append(missed, currentMinute)
		}
		return missed
	case "2":
		if len(missed) > 0 {
			return []int64{missed[len(missed)-1]}
		}
		if currentDue {
			return []int64{currentMinute}
		}
		return nil
	default: // "3"
		if currentDue {
			return []int64{currentMinute}
		}
		return nil
	}
}

// runJob 执行任务并记录调度日志（对齐 NestJS runJob）
// 返回 executed=false 表示因禁止并发被跳过（不写日志），Once 据此报错
func (s *JobService) runJob(job basemodel.MonJob, handler func(int) error) (bool, error) {
	jl := basemodel.MonJobLog{
		JobName:      job.JobName,
		JobGroup:     job.JobGroup,
		InvokeTarget: job.InvokeTarget,
		CreateTime:   types.FlexTime{Time: time.Now().UTC()},
	}
	var execErr error
	switch {
	case job.TenantScope == "1" && s.tenantEnabled():
		execErr = s.runPerTenant(handler)
	case job.Concurrent == "1":
		// 禁止并发：抢运行锁，正在运行则跳过（对齐 NestJS withLock(runLockKey)）
		lockErr := rds.WithLock(context.Background(), s.Redis, rediskey.CronRunLock(job.JobID), jobRunLockTTL, func(_ context.Context) error {
			return handler(0)
		})
		if lockErr == rds.ErrLockNotAcquired {
			return false, nil // 已在别处运行，跳过
		}
		execErr = lockErr
	default:
		// 允许并发：直接执行（已在独立 goroutine 中）
		execErr = handler(0)
	}
	if execErr != nil {
		jobLog.Errorf("[Job] %s 执行失败: %v", job.JobName, execErr)
		jl.JobMessage = "执行失败了"
		jl.ExceptionInfo = execErr.Error()
		jl.Status = "1"
	} else {
		jl.JobMessage = "执行成功"
		jl.Status = "0"
	}
	if e := s.AddJobLog(&jl); e != nil {
		jobLog.Errorf("[Job] 写调度日志失败: %v", e)
	}
	return true, nil
}

// runPerTenant 按租户遍历执行（tenantScope='1'）。Go 无 ALS，租户号显式传入 handler
func (s *JobService) runPerTenant(handler func(int) error) error {
	if s.TenantIDList == nil {
		return handler(0)
	}
	ids, err := s.TenantIDList()
	if err != nil {
		return err
	}
	for _, tid := range ids {
		if err := handler(tid); err != nil {
			return err
		}
	}
	return nil
}

func (s *JobService) tenantEnabled() bool {
	return s.TenantEnabled != nil && s.TenantEnabled()
}

// Once 立即执行一次（用户手动触发，不抢分钟桶锁；禁止并发仍受运行锁约束）
func (s *JobService) Once(job basemodel.MonJob) error {
	handler, ok := s.getHandler(job.InvokeTarget)
	if !ok {
		return fmt.Errorf("该任务的 handler 未注册，无法执行")
	}
	executed, err := s.runJob(job, handler)
	if err != nil {
		return err
	}
	if !executed {
		return fmt.Errorf("任务仍在运行，已按禁止并发策略跳过")
	}
	return nil
}

// analysisInvokeTarget 校验 invoke_target 为已注册 handler（新增/编辑时校验，对齐 NestJS）
func (s *JobService) analysisInvokeTarget(invokeTarget string) error {
	if _, ok := s.getHandler(invokeTarget); !ok {
		return fmt.Errorf("调用目标未注册: %s", invokeTarget)
	}
	return nil
}

// misfireOrDefault 空策略默认 '3'（放弃执行）
func misfireOrDefault(p string) string {
	if p == "" {
		return "3"
	}
	return p
}

// ========== CRUD ==========

type jobListOpts struct {
	JobName  string
	JobGroup string
	Status   string
	PageNum  int
	PageSize int
}

// NewJobListOpts 供 handler 跨包构造查询条件
func NewJobListOpts(jobName, jobGroup, status string, pageNum, pageSize int) jobListOpts {
	return jobListOpts{JobName: jobName, JobGroup: jobGroup, Status: status, PageNum: pageNum, PageSize: pageSize}
}

func (s *JobService) list(opts jobListOpts) ([]basemodel.MonJob, int64, error) {
	q := s.DB.Model(&basemodel.MonJob{})
	if opts.JobName != "" {
		q = q.Where("job_name LIKE ?", "%"+opts.JobName+"%")
	}
	if opts.JobGroup != "" {
		q = q.Where("job_group = ?", opts.JobGroup)
	}
	if opts.Status != "" {
		q = q.Where("status = ?", opts.Status)
	}
	var total int64
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	var rows []basemodel.MonJob
	if opts.PageSize <= 0 {
		opts.PageSize = 10
	}
	if opts.PageNum <= 0 {
		opts.PageNum = 1
	}
	if err := q.Order("create_time ASC").Offset((opts.PageNum - 1) * opts.PageSize).Limit(opts.PageSize).Find(&rows).Error; err != nil {
		return nil, 0, err
	}
	return rows, total, nil
}

// JobList 分页查询任务列表
func (s *JobService) JobList(opts jobListOpts) ([]basemodel.MonJob, int64, error) {
	return s.list(opts)
}

// AddJob 新增任务
func (s *JobService) AddJob(job *basemodel.MonJob) error {
	if err := s.analysisInvokeTarget(job.InvokeTarget); err != nil {
		return err
	}
	now := time.Now().UTC()
	job.CreateTime = types.FlexTime{Time: now}
	job.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(job).Error
}

// UpdateJob 编辑任务
func (s *JobService) UpdateJob(job *basemodel.MonJob) error {
	if err := s.analysisInvokeTarget(job.InvokeTarget); err != nil {
		return err
	}
	return s.DB.Model(&basemodel.MonJob{}).Where("job_id = ?", job.JobID).Updates(map[string]interface{}{
		"job_name":        job.JobName,
		"job_group":       job.JobGroup,
		"invoke_target":   job.InvokeTarget,
		"cron_expression": job.CronExpression,
		"misfire_policy":  job.MisfirePolicy,
		"concurrent":      job.Concurrent,
		"status":          job.Status,
		"tenant_scope":    job.TenantScope,
		"remark":          job.Remark,
		"update_by":       job.UpdateBy,
		"update_time":     time.Now().UTC(),
	}).Error
}

// OneJob 通过 id 查询
func (s *JobService) OneJob(jobID int) (*basemodel.MonJob, error) {
	var job basemodel.MonJob
	if err := s.DB.Where("job_id = ?", jobID).First(&job).Error; err != nil {
		return nil, err
	}
	return &job, nil
}

// DeleteJob 删除任务（一条 IN SQL）
func (s *JobService) DeleteJob(jobIDs []int) error {
	if len(jobIDs) == 0 {
		return nil
	}
	return s.DB.Where("job_id IN (?)", jobIDs).Delete(&basemodel.MonJob{}).Error
}

// ChangeStatus 更改任务状态（仅持久化，下一次 tick 自动按新状态调度）
func (s *JobService) ChangeStatus(jobID int, status, updateBy string) error {
	return s.DB.Model(&basemodel.MonJob{}).Where("job_id = ?", jobID).Updates(map[string]interface{}{
		"status":      status,
		"update_by":   updateBy,
		"update_time": time.Now().UTC(),
	}).Error
}

// ========== 调度日志 ==========

func (s *JobService) AddJobLog(jl *basemodel.MonJobLog) error {
	if jl.CreateTime.Time.IsZero() {
		jl.CreateTime = types.FlexTime{Time: time.Now().UTC()}
	}
	return s.DB.Create(jl).Error
}

type jobLogListOpts struct {
	JobName   string
	JobGroup  string
	Status    string
	BeginTime string
	EndTime   string
	PageNum   int
	PageSize  int
}

// NewJobLogListOpts 供 handler 跨包构造查询条件
func NewJobLogListOpts(jobName, jobGroup, status, beginTime, endTime string, pageNum, pageSize int) jobLogListOpts {
	return jobLogListOpts{JobName: jobName, JobGroup: jobGroup, Status: status, BeginTime: beginTime, EndTime: endTime, PageNum: pageNum, PageSize: pageSize}
}

func (s *JobService) JobLogList(opts jobLogListOpts) ([]basemodel.MonJobLog, int64, error) {
	q := s.DB.Model(&basemodel.MonJobLog{})
	if opts.JobName != "" {
		q = q.Where("job_name LIKE ?", "%"+opts.JobName+"%")
	}
	if opts.JobGroup != "" {
		q = q.Where("job_group = ?", opts.JobGroup)
	}
	if opts.Status != "" {
		q = q.Where("status = ?", opts.Status)
	}
	if b, ok := utils.BizBeginToUtc(opts.BeginTime); ok {
		q = q.Where("create_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(opts.EndTime); ok {
		q = q.Where("create_time < ?", e)
	}
	var total int64
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	if opts.PageSize <= 0 {
		opts.PageSize = 10
	}
	if opts.PageNum <= 0 {
		opts.PageNum = 1
	}
	var rows []basemodel.MonJobLog
	if err := q.Order("create_time ASC").Offset((opts.PageNum - 1) * opts.PageSize).Limit(opts.PageSize).Find(&rows).Error; err != nil {
		return nil, 0, err
	}
	return rows, total, nil
}

func (s *JobService) DeleteJobLog(jobLogIDs []int) error {
	if len(jobLogIDs) == 0 {
		return nil
	}
	return s.DB.Where("job_log_id IN (?)", jobLogIDs).Delete(&basemodel.MonJobLog{}).Error
}

func (s *JobService) CleanJobLog() error {
	return s.DB.Where("1 = 1").Delete(&basemodel.MonJobLog{}).Error
}
