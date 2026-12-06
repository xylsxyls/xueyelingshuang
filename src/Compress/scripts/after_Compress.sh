#!/bin/bash
set -e
xueyelingshuang="${CLOUD_REBUILD_SDK_ROOT:-${xueyelingshuang:-${XUEYELINGSHUANG:?}}}"

rm -f -- "$xueyelingshuang/include/zstandard/zstd.h"
rm -f -- "$xueyelingshuang/include/zstandard/zstd_errors.h"