#!/bin/bash

if [ -z "$1" ]; then
  echo "error: 缺少项目名"
  echo "用法: $0 <项目名>"
  exit 1
fi

PROJECT_PATH=$1
SRC="$PWD/apps/void"
DST="$PWD/apps/$PROJECT_PATH"

if [ -e "$DST" ]; then
  echo "error: 项目 $PROJECT_PATH 已存在"
  exit 1
fi

if cp -r "$SRC" "$DST"; then
  echo "项目创建成功"
else
  echo "项目创建失败"
  exit 1
fi
