# 文件存储抽象（对齐 NestJS storage/file_storage.ts）
# local：本地磁盘（完整实现）；s3 / ftp / sftp：需第三方库，留清晰结构 + TODO（见下）
import os
from typing import Protocol

from app.core.response import ApiException
from app.log import get_logger

logger = get_logger("FileStorage")


# 存储策略协议（对齐 FileStorage 接口）
class FileStorage(Protocol):
    async def upload(self, storage_path: str, content: bytes, mime: str) -> str: ...

    async def delete(self, storage_path: str) -> None: ...

    async def get_content(self, storage_path: str) -> bytes: ...


# 拼接远程路径：base_path + storage_path（POSIX 风格，对齐 joinPosix）
def _join_posix(base_path: str | None, storage_path: str) -> str:
    base = (base_path or "").rstrip("/")
    rel = storage_path.lstrip("/")
    return f"{base}/{rel}" if base else rel


# 拼接访问 URL：domain + storage_path（对齐 buildUrl）
def _build_url(config: dict, storage_path: str) -> str:
    domain = (config.get("domain") or "").rstrip("/")
    return f"{domain}/{storage_path}"


# 本地磁盘存储：basePath 缺省落到 settings.upload_path（对齐主控配置目录）
class LocalStorage:
    def __init__(self, config: dict):
        self.config = config

    def _base_path(self) -> str:
        # 配置未给 basePath 时回落到全局上传目录（系统边界，允许取配置值）
        base = self.config.get("basePath")
        if base:
            return base
        from app.core.config import settings

        return settings.upload_path

    def _full(self, storage_path: str) -> str:
        return os.path.join(self._base_path(), storage_path)

    async def upload(self, storage_path: str, content: bytes, mime: str) -> str:
        full = self._full(storage_path)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "wb") as fp:
            fp.write(content)
        domain = self.config.get("domain") or ""
        return f"{domain}/{storage_path}".replace("\\", "/")

    async def delete(self, storage_path: str) -> None:
        try:
            os.unlink(self._full(storage_path))
        except FileNotFoundError:
            pass
        except Exception:
            # 删存储失败不阻断删记录（对齐 NestJS .catch(console.error)）
            logger.exception("删除存储文件失败")

    async def get_content(self, storage_path: str) -> bytes:
        with open(self._full(storage_path), "rb") as fp:
            return fp.read()


# S3 兼容存储占位：需 aioboto3/boto3，安装后按 endpoint/region/bucket/accessKey/secretKey 实现
# TODO 接入 S3：pip 依赖 aioboto3；put_object/delete_object/get_object 对齐 NestJS S3Storage
class S3Storage:
    def __init__(self, config: dict):
        self.config = config

    async def upload(self, storage_path: str, content: bytes, mime: str) -> str:
        raise ApiException("S3 存储尚未启用，请安装 aioboto3 后实现")

    async def delete(self, storage_path: str) -> None:
        raise ApiException("S3 存储尚未启用，请安装 aioboto3 后实现")

    async def get_content(self, storage_path: str) -> bytes:
        raise ApiException("S3 存储尚未启用，请安装 aioboto3 后实现")


# FTP 存储占位：需 aioftp，按 host/port/username/password/basePath 实现，每次操作开/关连接
# TODO 接入 FTP：pip 依赖 aioftp；实现时须按 config['allowSeparateTransferHost'] 控制 PASV 数据连接主机（默认拒绝 separate host 防 FTP bounce/SSRF，仅显式 true 放开，对齐 NestJS basic-ftp v6）
class FtpStorage:
    def __init__(self, config: dict):
        self.config = config

    async def upload(self, storage_path: str, content: bytes, mime: str) -> str:
        raise ApiException("FTP 存储尚未启用，请安装 aioftp 后实现")

    async def delete(self, storage_path: str) -> None:
        raise ApiException("FTP 存储尚未启用，请安装 aioftp 后实现")

    async def get_content(self, storage_path: str) -> bytes:
        raise ApiException("FTP 存储尚未启用，请安装 aioftp 后实现")


# SFTP 存储占位：需 asyncssh，按 host/port/username/password/basePath 实现
# TODO 接入 SFTP：pip 依赖 asyncssh
class SftpStorage:
    def __init__(self, config: dict):
        self.config = config

    async def upload(self, storage_path: str, content: bytes, mime: str) -> str:
        raise ApiException("SFTP 存储尚未启用，请安装 asyncssh 后实现")

    async def delete(self, storage_path: str) -> None:
        raise ApiException("SFTP 存储尚未启用，请安装 asyncssh 后实现")

    async def get_content(self, storage_path: str) -> bytes:
        raise ApiException("SFTP 存储尚未启用，请安装 asyncssh 后实现")


# 按存储类型创建策略实例（对齐 createStorage）
def create_storage(storage: str, config: dict) -> FileStorage:
    if storage == "s3":
        return S3Storage(config)
    if storage == "ftp":
        return FtpStorage(config)
    if storage == "sftp":
        return SftpStorage(config)
    return LocalStorage(config)
