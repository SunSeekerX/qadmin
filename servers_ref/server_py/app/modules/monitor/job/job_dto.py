# 定时任务入参：字段 camelCase 对齐前端（对齐 NestJS req-job.dto.ts）
from typing import Optional

from pydantic import BaseModel


# 日期范围参数（对齐 ParamsDto，北京时间字符串）
class ParamsDto(BaseModel):
    beginTime: Optional[str] = None
    endTime: Optional[str] = None


# 新增/编辑任务（jobId 缺省为新增，对齐 ReqAddJob = OmitType(Job,['jobId']) 与 PUT 体 Job）
class JobSaveDto(BaseModel):
    jobId: Optional[int] = None
    jobName: str
    jobGroup: str = "DEFAULT"
    invokeTarget: str
    cronExpression: str = ""
    misfirePolicy: str = "3"
    concurrent: str = "1"
    status: str = "0"
    tenantScope: str = "0"
    remark: Optional[str] = None


# 更新任务状态（对齐 ReqChangStatusDto）
class ChangeStatusDto(BaseModel):
    jobId: int
    status: str


# 执行一次任务（对齐 ReqJobRunDto，jobGroup 入参但实际只用 jobId）
class JobRunDto(BaseModel):
    jobGroup: Optional[str] = None
    jobId: int
