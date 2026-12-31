# 配置加载：按 APP_ENV 读取 .env.<env>，全部必填，缺失即启动失败（fail-fast，无代码侧默认回退）
import os

from pydantic_settings import BaseSettings, SettingsConfigDict

# 环境选择：默认 development（对齐 Go），真实配置值全部来自 .env 文件
APP_ENV = os.environ.get("APP_ENV", "development")
ENV_FILE = f".env.{APP_ENV}"


class Settings(BaseSettings):
    model_config = SettingsConfigDict(
        env_file=ENV_FILE,
        env_file_encoding="utf-8",
        case_sensitive=False,
        extra="ignore",
    )

    # 应用
    app_env: str
    server_port: int
    api_global_prefix: str
    is_open_doc: bool
    is_demo_env: bool
    disable_cron: bool = False
    tenant_enable: bool
    token_period: int = 30 * 86400
    admin_session_max_period: int = 0
    admin_session_idle_period: int = 7 * 86400
    # WebSocket 网关开关（WEBSOCKET_ENABLE=true 启用；默认关，对齐 NestJS env.websocketEnable）
    websocket_enable: bool = False
    # API 访问日志开关（操作/错误日志始终记录；纯访问日志高并发可关）
    api_access_log_enable: bool = True
    # 日志保留天数（定时清理；0=不清理）
    api_access_log_retention_days: int = 7
    api_error_log_retention_days: int = 30

    # AI 诊断公开通道开关（对齐 NestJS MON_DIAG_PUBLIC_ENABLED）：默认关，关时 /monitor/diag/* 全 404
    mon_diag_public_enabled: bool = False

    # i18n 国际化（对齐 NestJS env.ts）：默认按 Accept-Language 协商语言
    # I18N_ENABLED=false 关闭协商，固定用 i18n_default_lang（只服务中国大陆时设 false 即全程中文）
    # I18N_FORCE_LANG 强制锁定某语言（即使 enabled），优先级高于协商
    i18n_enabled: bool = True
    i18n_default_lang: str = "zh-CN"
    i18n_force_lang: str = ""

    # 鉴权（必须与其它后端一致）
    jwt_secret: str

    # 数据库
    db_host: str
    db_port: int
    db_database: str
    db_user: str
    db_password: str
    db_pool_size: int
    db_max_overflow: int
    db_echo: bool

    # Redis
    redis_host: str
    redis_port: int
    redis_db: int
    redis_password: str

    # 上传目录
    upload_path: str

    # ClickHouse（仅分析用，弱依赖）：缺失/连不上不 fail-fast，启动探活失败也继续，业务不依赖其查询结果
    # [人工决策-2026-06-20 17:26:57] 引入 ClickHouse（仅分析用，弱依赖）。HTTP 接口(8123)，零 native 依赖
    # 默认值仅为弱依赖兜底（CH 未配置时不崩、走降级），非内部必需配置的防御性回退
    clickhouse_url: str = "http://localhost:8123"
    clickhouse_user: str = "default"
    clickhouse_password: str = ""
    clickhouse_database: str = "qadmin_dev"
    # DDL 文件目录（ddl-content/schema-diff/execute-ddl 读取），缺失时按 cwd 相对 ../../server_data/shared/clickhouse 兜底
    clickhouse_ddl_dir: str = ""

    @property
    def session_max_seconds(self) -> int:
        maximum = self.admin_session_max_period if self.admin_session_max_period > 0 else self.token_period
        return max(60, maximum) if maximum > 0 else 30 * 86400

    @property
    def session_idle_seconds(self) -> int:
        idle = self.admin_session_idle_period
        return min(idle if idle > 0 else 7 * 86400, self.session_max_seconds)

    @property
    def is_dev(self) -> bool:
        return self.app_env == "development"

    # SQLAlchemy 异步 DSN（asyncmy 驱动，UTC，utf8mb4）
    @property
    def db_dsn(self) -> str:
        return (
            f"mysql+asyncmy://{self.db_user}:{self.db_password}"
            f"@{self.db_host}:{self.db_port}/{self.db_database}?charset=utf8mb4"
        )


settings = Settings()
