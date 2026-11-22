#!/usr/bin/env bash
set -euo pipefail

cd /www/wwwroot/qadmin
# 保留原站点配置与证书目录，沿用原发布替换行为。
sha256sum -c SHA256SUMS
rm -rf -- _new_release
mkdir _new_release
tar -zxf dist.tar.gz -C _new_release
find . -mindepth 1 \( -name _new_release -o -name .htaccess -o -name .user.ini -o -name favicon.ico -o -name dist.tar.gz -o -name deploy.sh -o -name SHA256SUMS -o -name .well-known \) -prune -o -print0 | xargs -0 rm -rf
cp -a _new_release/. ./
rm -rf -- _new_release dist.tar.gz
