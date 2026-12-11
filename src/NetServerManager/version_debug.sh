#!/usr/bin/env bash
set -e

"$CLOUD_REBUILD" NetWork 32 dll debug same
"$CLOUD_REBUILD" LibuvTcp 32 dll debug same
"$CLOUD_REBUILD" CDump 32 dll debug same
"$CLOUD_REBUILD" CRandom 32 dll debug same
"$CLOUD_REBUILD" NetSender 32 dll debug same
