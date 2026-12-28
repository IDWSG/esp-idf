#!/bin/bash

if [ -z "$1" ]; then
  echo "error: 缺少项目名"
  echo "用法: $0 <项目名>"
  exit 1
fi

PROJECT_PATH=$1

if [[ ! "$PROJECT_PATH" =~ ^[A-Za-z0-9_-]+$ ]]; then
  echo "error: 项目名只能包含字母、数字、下划线和连字符"
  echo "用法: $0 <项目名>"
  exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SRC="$SCRIPT_DIR/void"
DST="$SCRIPT_DIR/$PROJECT_PATH"

if [ -e "$DST" ]; then
  echo "error: 项目 $PROJECT_PATH 已存在"
  exit 1
fi

if ! cp -r "$SRC" "$DST"; then
  echo "项目创建失败: 复制模板失败"
  exit 1
fi

if ! sed -i "s/^project(void)/project(${PROJECT_PATH})/" "$DST/CMakeLists.txt"; then
  echo "项目创建失败: 修改 CMakeLists.txt 失败"
  exit 1
fi

# # 同步更新 .clangd 中的编译数据库路径（如存在）
# if [ -f "$DST/.clangd" ]; then
#   sed -i "s|CompilationDatabase: apps/void|CompilationDatabase: apps/${PROJECT_PATH}|" "$DST/.clangd"
# fi

echo "项目创建成功: $DST"
