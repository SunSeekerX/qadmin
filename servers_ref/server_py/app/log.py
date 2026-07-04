# 统一日志：对齐 llysc/NestJS 行格式（权威参考 server_go/pkg/logger/nest_encoder.go、
# server_rust/crates/core/src/pretty_log.rs；同族 formatter 见 server_php/app/common/NestLogFormatter.php、
# server_csharp/src/common/nest_log_formatter.cs）
# 行格式：[Python] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [ctx] message
# LEVEL 5 字符右对齐：DEBUG / "  LOG"(INFO) / " WARN" / ERROR / FATAL
# 时间为业务时区墙钟（复用 app.libs.BIZ_TZ 单一入口）；WARN 及以上 -> stderr，其余 -> stdout
# 容器 entrypoint 已 tee stdout->app.log / stderr->err.log 并轮转，本模块不管落盘
import logging
import os
import sys
from datetime import datetime

from app.libs import BIZ_TZ

# PID 进程级缓存（对齐 go/rust 的 pid 缓存）
_PID = os.getpid()

# 日志级别 -> 5 字符右对齐标签（对齐 NestJS/go/rust/php/cs）
_LEVEL_LABELS = {
    logging.DEBUG: "DEBUG",
    logging.INFO: "  LOG",
    logging.WARNING: " WARN",
    logging.ERROR: "ERROR",
    logging.CRITICAL: "FATAL",
}

_configured = False


# NestJS 风格单行渲染；异常/堆栈另起行追加（对齐 go/rust 在 message 后换行接 stack）
class NestFormatter(logging.Formatter):
    def format(self, record: logging.LogRecord) -> str:
        biz_time = datetime.fromtimestamp(record.created, BIZ_TZ).strftime("%Y/%m/%d %H:%M:%S")
        level = _LEVEL_LABELS.get(record.levelno) or record.levelname[:5].rjust(5)
        ctx = record.name if record.name and record.name != "root" else "App"
        line = f"[Python] {_PID}  - {biz_time}  {level} [{ctx}] {record.getMessage()}"
        if record.exc_info:
            line += "\n" + self.formatException(record.exc_info)
        if record.stack_info:
            line += "\n" + self.formatStack(record.stack_info)
        return line


# 取带 ctx 的 logger（业务代码入口）：ctx 即渲染进 [ctx]，用消息原有的 [xxx] 名
def get_logger(ctx: str) -> logging.Logger:
    return logging.getLogger(ctx)


# 配置 root + stdout/stderr 双 handler，并接管 uvicorn 系列 logger（幂等）
# 应用启动时（app/__init__.py import 期）尽早调用，早于 uvicorn 打印启动日志
def init_logging() -> None:
    global _configured
    if _configured:
        return
    _configured = True

    formatter = NestFormatter()

    # stdout：只放行 < WARNING（DEBUG/INFO）
    stdout_handler = logging.StreamHandler(sys.stdout)
    stdout_handler.setFormatter(formatter)
    stdout_handler.addFilter(lambda record: record.levelno < logging.WARNING)

    # stderr：WARNING 及以上
    stderr_handler = logging.StreamHandler(sys.stderr)
    stderr_handler.setFormatter(formatter)
    stderr_handler.setLevel(logging.WARNING)

    root = logging.getLogger()
    root.handlers = [stdout_handler, stderr_handler]
    root.setLevel(logging.INFO)

    # 接管 uvicorn 系列 logger：清默认 handler + 传播到 root，使框架日志也统一格式
    # uvicorn 命令行拉起时 Config 先装默认 handler，本 init 在 import app 期运行、晚于其配置，故清理生效
    for name in ("uvicorn", "uvicorn.access", "uvicorn.error"):
        uvicorn_logger = logging.getLogger(name)
        uvicorn_logger.handlers = []
        uvicorn_logger.propagate = True

    # httpx 每请求 INFO 日志（代理压测大量外呼会淹没）压到 WARNING，保持迁移前三方 INFO 不外显的行为
    logging.getLogger("httpx").setLevel(logging.WARNING)
