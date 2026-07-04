# app 包初始化：最早接线统一日志（uvicorn 命令行 `uvicorn app.main:app` 拉起时，
# import app.main 会先执行本文件，任何 app.* 子模块 import 期即已配置为统一格式）
from app.log import init_logging

init_logging()
