# 文件模块实体：列定义对齐 migrate_pending.sql file_config / file
# 两表均为全局共享（超管管理），NestJS 继承 BaseEntity 而非 TenantBaseEntity，故无 tenant_id、不隔离
from sqlalchemy import JSON, Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


# 文件存储配置（等价芋道 infra_file_config），上传走 master='1' 的主配置
class FileConfig(Base, BaseEntity):
    __tablename__ = "file_config"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(64))
    storage: Mapped[str] = mapped_column("storage", String(16), default="local")
    config: Mapped[dict] = mapped_column("config", JSON)
    master: Mapped[str] = mapped_column("master", String(1), default="0")


# 文件记录（表名 file），程序关联 config_id
class FileRecord(Base, BaseEntity):
    __tablename__ = "file"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    config_id: Mapped[int] = mapped_column("config_id", Integer, default=0)
    name: Mapped[str] = mapped_column("name", String(255), default="")
    path: Mapped[str] = mapped_column("path", String(512), default="")
    url: Mapped[str] = mapped_column("url", String(1024), default="")
    type: Mapped[str] = mapped_column("type", String(128), default="")
    size: Mapped[int] = mapped_column("size", Integer, default=0)
