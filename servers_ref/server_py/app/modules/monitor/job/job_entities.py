# 定时任务实体：列定义逐字对齐 init.sql job / job_log 表 + migrate_pending tenant_scope
# Job 继承 BaseEntity（含 create_time/update_time/create_by/update_by/remark/version）
# JobLog 不继承 BaseEntity（对齐 NestJS JobLog 仅 create_time，无 update_by/version/remark）
from datetime import datetime

from sqlalchemy import Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


class Job(Base, BaseEntity):
    __tablename__ = "sys_job"
    job_id: Mapped[int] = mapped_column("job_id", Integer, primary_key=True, autoincrement=True)
    job_name: Mapped[str] = mapped_column("job_name", String(64), default="")
    job_group: Mapped[str] = mapped_column("job_group", String(64), default="DEFAULT")
    invoke_target: Mapped[str] = mapped_column("invoke_target", String(225), default=None)
    cron_expression: Mapped[str] = mapped_column("cron_expression", String(225), default="")
    misfire_policy: Mapped[str] = mapped_column("misfire_policy", String(20), default="3")
    concurrent: Mapped[str] = mapped_column("concurrent", String(1), default="1")
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    # 租户范围（0系统级忽略租户 1按租户遍历），migrate_pending 行 109-110 追加列
    tenant_scope: Mapped[str] = mapped_column("tenant_scope", String(1), default="0")


class JobLog(Base):
    __tablename__ = "mon_job_log"
    job_log_id: Mapped[int] = mapped_column("job_log_id", Integer, primary_key=True, autoincrement=True)
    job_name: Mapped[str] = mapped_column("job_name", String(64))
    job_group: Mapped[str] = mapped_column("job_group", String(64))
    invoke_target: Mapped[str] = mapped_column("invoke_target", String(500))
    job_message: Mapped[str] = mapped_column("job_message", String(500), default=None)
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    exception_info: Mapped[str] = mapped_column("exception_info", String(2000), default="")
    create_time: Mapped[datetime] = mapped_column("create_time")
