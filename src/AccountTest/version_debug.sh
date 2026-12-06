#!/bin/sh
account_bit=${1:-32}
"$CLOUD_REBUILD" Account "$account_bit" lib debug same || exit $?
"$CLOUD_REBUILD" PlatformTest "$account_bit" lib debug same || exit $?