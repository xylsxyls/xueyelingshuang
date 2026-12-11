#!/usr/bin/env bash
set -e

"$CLOUD_REBUILD" NetWork 64 lib release same
"$CLOUD_REBUILD" LibuvTcp 64 lib release same
"$CLOUD_REBUILD" CDump 64 lib release same
"$CLOUD_REBUILD" CRandom 64 lib release same
"$CLOUD_REBUILD" NetSender 64 lib release same
